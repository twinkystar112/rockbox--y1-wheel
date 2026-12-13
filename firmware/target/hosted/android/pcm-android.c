/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (c) 2010 Thomas Martitz
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/

#include <jni.h>
#include <stdbool.h>
#include <string.h>
#define _SYSTEM_WITH_JNI /* for getJavaEnvironment */
#include <pthread.h>
#include "system.h"
#include "kernel.h"
#include "debug.h"
#include "pcm.h"
#include "pcm-internal.h"
#include "pcm_sampr.h"
#include "pcm_sink.h"
#include "audiohw.h"

extern JNIEnv *env_ptr;

/* infos about our pcm chunks */
static const void *pcm_data_start;
static size_t  pcm_data_size;
static int     audio_locked = 0;
static pthread_mutex_t audio_lock_mutex = PTHREAD_MUTEX_INITIALIZER;

/* cache frequently called methods */
static jmethodID play_pause_method;
static jmethodID stop_method;
static jmethodID set_volume_method;
#ifdef INNIOASIS_Y1
static jmethodID set_balance_method;
#endif
static jmethodID write_method;
static jclass    RockboxPCM_class;
static jobject   RockboxPCM_instance;


/*
 * mutex lock/unlock wrappers neatness' sake
 */
/* ---- volume boost ----------------------------------------------------
 * Android's stream volume tops out where Rockbox's 0 dB is, which on some
 * players (the Y1) is quiet. The boost multiplies the samples on their way
 * to Android. Up to a knee (-3 dBFS) the gain is linear; above it the curve
 * bends smoothly toward full scale, so a loud master is rounded off rather
 * than hard-clipped. The curve is a table: 0..32767*gain -> 0..32767. */
static int boost_q12 = 4096;               /* gain in 4.12; 4096 = off */
static int16_t boost_curve[1024 + 1];      /* by |x*gain| >> shift */
static int boost_shift;

/* 10^(dB/20) in 4.12, 0..12 dB (no libm in this build) */
static const int boost_gain_q12[VOLUME_BOOST_MAX_DB + 1] = { 4096, 4596, 5157, 5786, 6492, 7284, 8173, 9170, 10289, 11544, 12953, 14533, 16306 };

/* tanh, close enough for a soft knee: x(27+x^2)/(27+9x^2) reaches 1 at
 * x = 3 and rises all the way there */
static float soft_tanh(float x)
{
    if (x >= 3.0f)
        return 1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

static int16_t boost_shape(float y)        /* y >= 0, in sample units */
{
    const float fs = 32767.0f, knee = fs * 0.708f;   /* -3 dBFS */
    if (y <= knee)
        return (int16_t)(y + 0.5f);
    float r = fs - knee;
    float v = knee + r * soft_tanh((y - knee) / r);
    return (int16_t)(v > fs ? fs : v + 0.5f);
}

void audiohw_set_volume_boost(int db)
{
    if (db < 0) db = 0;
    if (db > VOLUME_BOOST_MAX_DB) db = VOLUME_BOOST_MAX_DB;
    float g = boost_gain_q12[db] / 4096.0f;
    /* table over the boosted range: 32768*g fits in 1024 steps of 2^shift */
    int shift = 5;
    while ((32768.0f * g) / (1 << shift) > 1024.0f)
        shift++;
    for (int i = 0; i <= 1024; i++)
        boost_curve[i] = boost_shape((float)(i << shift));
    boost_shift = shift;
    boost_q12 = boost_gain_q12[db];
}

static void boost_apply(int16_t *s, size_t n)
{
    const int g = boost_q12, sh = boost_shift;
    const int knee = (int)(32767 * 0.708f);
    for (size_t i = 0; i < n; i++)
    {
        int y = (s[i] * g) >> 12;
        int a = y < 0 ? -y : y;
        if (a > knee)
        {   /* interpolate the curve */
            int idx = a >> sh, frac = a & ((1 << sh) - 1);
            if (idx >= 1024) { idx = 1023; frac = (1 << sh); }
            int v = boost_curve[idx] +
                    (((boost_curve[idx + 1] - boost_curve[idx]) * frac) >> sh);
            y = y < 0 ? -v : v;
        }
        s[i] = (int16_t)y;
    }
}

static inline void lock_audio(void)
{
    pthread_mutex_lock(&audio_lock_mutex);
}

static inline void unlock_audio(void)
{
    pthread_mutex_unlock(&audio_lock_mutex);
}

/*
 * write pcm samples to the hardware. Calls AudioTrack.write directly (which
 * is usually a blocking call)
 *
 * temp_array is not strictly needed as a parameter as we could
 * create it here, but that would result in frequent garbage collection
 *
 * it is called from the PositionMarker callback of AudioTrack
 **/
JNIEXPORT jint JNICALL
Java_org_rockbox_RockboxPCM_nativeWrite(JNIEnv *env, jobject this,
                                        jbyteArray temp_array, jint max_size)
{
    bool new_buffer = false;

    lock_audio();

    jint left = max_size;

    if (!pcm_data_size) /* get some initial data */
    {
        new_buffer = pcm_play_dma_complete_callback(PCM_DMAST_OK,
                            &pcm_data_start, &pcm_data_size);
    }

    while(left > 0 && pcm_data_size)
    {
        jint ret;
        static int16_t scratch[8192];
        bool boosted = boost_q12 != 4096;
        jsize transfer_size = MIN((size_t)left, pcm_data_size);
        if (boosted)    /* through a scratch copy, never the mixer's buffer */
            transfer_size = MIN((size_t)transfer_size, sizeof(scratch));
        /* decrement both by the amount we're going to write */
        pcm_data_size -= transfer_size; left -= transfer_size;
        if (boosted)
        {
            memcpy(scratch, pcm_data_start, transfer_size);
            boost_apply(scratch, transfer_size / 2);   /* 16-bit samples */
            (*env)->SetByteArrayRegion(env, temp_array, 0,
                                       transfer_size, (jbyte*)scratch);
        }
        else
            (*env)->SetByteArrayRegion(env, temp_array, 0,
                                        transfer_size, (jbyte*)pcm_data_start);

        if (new_buffer)
        {
            new_buffer = false;
            pcm_play_dma_status_callback(PCM_DMAST_STARTED);
        }
        /* SetByteArrayRegion copies, which enables us to unlock audio. This
         * is good because the below write() call almost certainly block.
         * This allows the mixer to be clocked at a regular interval which vastly
         * improves responsiveness when pausing/stopping playback */
        unlock_audio();
        ret = (*env)->CallIntMethod(env, this, write_method,
                                            temp_array, 0, transfer_size);
        lock_audio();

        /* check if still playing. might have changed during the write() call */
        if (!pcm_is_playing())
            break;

        if (ret < 0)
        {
            unlock_audio();
            return ret;
        }

        if (pcm_data_size == 0) /* need new data */
        {
            new_buffer = pcm_play_dma_complete_callback(PCM_DMAST_OK,
                                &pcm_data_start, &pcm_data_size);
        }
        else /* increment data pointer and feed more */
            pcm_data_start += transfer_size;
    }

    if (new_buffer)
        pcm_play_dma_status_callback(PCM_DMAST_STARTED);

    unlock_audio();
    return max_size - left;
}

static void sink_lock(void)
{
    if (++audio_locked == 1)
        lock_audio();
}

static void sink_unlock(void)
{
    if (--audio_locked == 0)
        unlock_audio();
}

static void sink_set_freq(uint16_t freq)
{
    (void)freq;
}

static void sink_dma_start(const void *addr, size_t size)
{
    pcm_data_start = addr;
    pcm_data_size = size;

    (*env_ptr)->CallVoidMethod(env_ptr,
                               RockboxPCM_instance,
                               play_pause_method,
                               0);
}

static void sink_dma_stop(void)
{
    /* NOTE: due to how pcm_play_dma_complete_callback() works, this is
     * possibly called from nativeWrite(), i.e. another (host) thread
     * => need to discover the appropriate JNIEnv* */
    JNIEnv* env = getJavaEnvironment();
    (*env)->CallVoidMethod(env,
                           RockboxPCM_instance,
                           stop_method);
}

static void sink_dma_init(void)
{
    /* in order to have background music playing after leaving the activity,
     * we need to allocate the PCM object from the Rockbox thread (the Activity
     * runs in a separate thread because it would otherwise kill us when
     * stopping it)
     *
     * Luckily we only reference the PCM object from here, so it's safe (and
     * clean) to allocate it here
     **/
    JNIEnv e = *env_ptr;
    /* get the class and its constructor */
    RockboxPCM_class = e->FindClass(env_ptr, "org/rockbox/RockboxPCM");
    jmethodID constructor = e->GetMethodID(env_ptr, RockboxPCM_class, "<init>", "()V");
    /* instance = new RockboxPCM() */
    RockboxPCM_instance = e->NewObject(env_ptr, RockboxPCM_class, constructor);
    /* cache needed methods */
    play_pause_method = e->GetMethodID(env_ptr, RockboxPCM_class, "play_pause", "(Z)V");
    set_volume_method = e->GetMethodID(env_ptr, RockboxPCM_class, "set_volume", "(I)V");
#ifdef INNIOASIS_Y1
    set_balance_method = e->GetMethodID(env_ptr, RockboxPCM_class, "set_balance", "(I)V");
#endif
    stop_method       = e->GetMethodID(env_ptr, RockboxPCM_class, "stop", "()V");
    write_method      = e->GetMethodID(env_ptr, RockboxPCM_class, "write", "([BII)I");
}

static void sink_dma_postinit(void)
{
}

void pcm_set_mixer_volume(int volume)
{
    (*env_ptr)->CallVoidMethod(env_ptr, RockboxPCM_instance, set_volume_method, volume);
}

#ifdef INNIOASIS_Y1
void pcm_set_balance(int balance)
{
    (*env_ptr)->CallVoidMethod(env_ptr, RockboxPCM_instance, set_balance_method, balance);
}
#endif

/*
 * release audio resources */
void pcm_shutdown(void)
{
    JNIEnv e = *env_ptr;
    jmethodID release = e->GetMethodID(env_ptr, RockboxPCM_class, "release", "()V");
    e->CallVoidMethod(env_ptr, RockboxPCM_instance, release);
    pthread_mutex_destroy(&audio_lock_mutex);
}

struct pcm_sink builtin_pcm_sink = {
    .caps = {
        .samprs       = hw_freq_sampr,
        .num_samprs   = HW_NUM_FREQ,
        .default_freq = HW_FREQ_DEFAULT,
        .volume_type  = PCM_NATIVE_VOLUME_TYPE,
    },
    .ops = {
        .init     = sink_dma_init,
        .postinit = sink_dma_postinit,
        .set_freq = sink_set_freq,
        .lock     = sink_lock,
        .unlock   = sink_unlock,
        .play     = sink_dma_start,
        .stop     = sink_dma_stop,
    },
};

JNIEXPORT void JNICALL
Java_org_rockbox_RockboxPCM_postVolumeChangedEvent(JNIEnv *env,
                                                   jobject this,
                                                   jint volume)
{
    (void) env;
    (void) this;
    /* for the main queue, the volume will be available through
     * button_get_data() */
    queue_broadcast(SYS_VOLUME_CHANGED, volume);
}
