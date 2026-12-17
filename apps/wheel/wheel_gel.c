/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Y1 Wheel edition - the "Aero" glossy finish (see wheel_gel.h).
 *
 * A gel bar is a highlight band over the upper ~45% (a bright rim line,
 * then a soft sheen fading down), a crisp change at the "waterline", and
 * a deeper body that brightens again towards the bottom, as light passing
 * through coloured glass does.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 ****************************************************************************/
#include <string.h>
#include "config.h"
#include "system.h"
#include "lcd.h"
#include "settings.h"
#include "wheel_gel.h"
#if (CONFIG_PLATFORM & PLATFORM_HOSTED)
#include "wheel_palette.h"
#ifndef __PCTOOL__
#include "audio.h"
#include "metadata.h"
#include "font.h"
#include "rbunicode.h"
#include "string-extra.h"
#endif
#endif

bool wheel_aero_on(void)
{
#ifdef HAVE_LCD_COLOR
    return global_settings.wheel_aero && global_settings.wheel_style != 1 &&
           (strstr((char *)global_settings.sbs_file, "Wheel") != NULL ||
            global_settings.sbs_file[0] == '\0');
#else
    return false;
#endif
}

/* ---------------- colour maths on 0xRRGGBB (used for files too) ---------------- */
unsigned wheel_rgb_blend(unsigned a, unsigned b, int pct)
{
    if (pct <= 0) return a;
    if (pct >= 100) return b;
    unsigned out = 0;
    for (int sh = 0; sh <= 16; sh += 8)
    {
        int x = (a >> sh) & 0xff, y = (b >> sh) & 0xff;
        out |= (unsigned)(x + (y - x) * pct / 100) << sh;
    }
    return out;
}

static int rgb_luma(unsigned c)
{
    return (((c >> 16) & 0xff) * 30 + ((c >> 8) & 0xff) * 59 + (c & 0xff) * 11) / 100;
}

unsigned wheel_rgb_gel(unsigned top, unsigned bottom, int k, int h, int strength)
{
    const unsigned white = 0xffffff, black = 0;
    if (h < 2)
        return top;
    strength = strength * wheel_gloss_pct() / 100;
    /* the colour underneath goes from top to bottom; the gel lights it */
    unsigned base = wheel_rgb_blend(top, bottom, k * 100 / (h - 1));
    int mid = (h * 45 + 50) / 100;
    if (mid < 1)
        mid = 1;
    if (k <= 0) /* rim light */
        return wheel_rgb_blend(base, white, 52 * strength / 100);
    if (k < mid) /* the sheen, fading down to the waterline */
    {
        int span = mid > 2 ? mid - 2 : 1;
        int a = 36 - 24 * (k - 1) / span;
        return wheel_rgb_blend(base, white, a * strength / 100);
    }
    if (k == h - 1 && h >= 5) /* lower edge */
        return wheel_rgb_blend(base, black, 12 * strength / 100);
    /* the body: deepest under the waterline, lit again at the bottom */
    int n = h - 1 - mid;
    int t = n > 0 ? (k - mid) * 100 / n : 0;
    unsigned deep = wheel_rgb_blend(base, black, 8 * strength / 100);
    unsigned glow = wheel_rgb_blend(base, white, 14 * strength / 100);
    return wheel_rgb_blend(deep, glow, t);
}

int wheel_rgb_strength_for(unsigned base, unsigned text)
{
    /* light text on a dark bar: less sheen so the text keeps its contrast */
    return rgb_luma(text) > rgb_luma(base) + 40 ? 55 : 100;
}

static unsigned roles[WHEEL_ROLES];

unsigned wheel_role_colour(unsigned c)
{
    if ((c & 0xff000000u) == WHEEL_ROLE_FLAG)
    {
        unsigned r = c & 0xff;
        return r < WHEEL_ROLES ? roles[r] : 0;
    }
    return c;
}

void wheel_role_set(int role, unsigned lcd_colour)
{
    if (role >= 0 && role < WHEEL_ROLES)
        roles[role] = lcd_colour;
}

int wheel_gloss_pct(void)
{
    static const int pct[3] = { 55, 100, 145 };
    int g = global_settings.wheel_gloss;
    return pct[g >= 0 && g < 3 ? g : 1];
}

int wheel_corner_radius(void)
{
    static const int r[3] = { 0, 6, 12 };
    if (wheel_nocturna())
        return 12;  /* Nocturna: soft pills and covers, whatever Corners says */
    int c = global_settings.wheel_corners;
    return r[c >= 0 && c < 3 ? c : 0];
}

#ifdef HAVE_LCD_COLOR
#define WHITE LCD_RGBPACK(255, 255, 255)
#define BLACK LCD_RGBPACK(0, 0, 0)

static unsigned to_rgb(unsigned c)
{
    return ((unsigned)RGB_UNPACK_RED(c) << 16) | (RGB_UNPACK_GREEN(c) << 8) | RGB_UNPACK_BLUE(c);
}

static unsigned to_lcd(unsigned c)
{
    return LCD_RGBPACK((c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff);
}

unsigned wheel_blend(unsigned a, unsigned b, int pct)
{
    return to_lcd(wheel_rgb_blend(to_rgb(a), to_rgb(b), pct));
}

unsigned wheel_gel_row(unsigned top, unsigned bottom, int k, int h, int strength)
{
    return to_lcd(wheel_rgb_gel(to_rgb(top), to_rgb(bottom), k, h, strength));
}

unsigned wheel_groove_row(unsigned base, int k, int h)
{
    if (k <= 0)
        return wheel_blend(base, BLACK, h > 3 ? 14 : 8);
    int t = h > 2 ? (k - 1) * 100 / (h - 2) : 100;
    return wheel_blend(wheel_blend(base, BLACK, 4), WHITE, 30 * t / 100);
}

int wheel_gel_strength_for(unsigned base, unsigned text)
{
    return wheel_rgb_strength_for(to_rgb(base), to_rgb(text));
}

void wheel_gel_part(struct screen *d, int x, int y, int w, int h,
                    unsigned top, unsigned bottom, int total_h, int offset,
                    int strength)
{
    if (w <= 0 || h <= 0)
        return;
    unsigned fg = d->get_foreground();
    for (int k = 0; k < h; k++)
    {
        d->set_foreground(wheel_gel_row(top, bottom, offset + k, total_h, strength));
        d->hline(x, x + w - 1, y + k);
    }
    d->set_foreground(fg);
}

void wheel_gel_rect(struct screen *d, int x, int y, int w, int h,
                    unsigned top, unsigned bottom, int strength)
{
    wheel_gel_part(d, x, y, w, h, top, bottom, h, 0, strength);
}

bool wheel_skin_is_wheel(void)
{
    return strstr((char *)global_settings.sbs_file, "Wheel") != NULL ||
           global_settings.sbs_file[0] == '\0';
}

bool wheel_nocturna(void)
{
    return global_settings.wheel_style == 1 && wheel_skin_is_wheel();
}

static int isqrt(unsigned v)
{
    unsigned r = 0, bit = 1u << 30;
    while (bit > v)
        bit >>= 2;
    while (bit)
    {
        if (v >= r + bit)
        {
            v -= r + bit;
            r = (r >> 1) + bit;
        }
        else
            r >>= 1;
        bit >>= 2;
    }
    return r;
}

/* how much of pixel (i, j) of a w x h box is inside its rounded corners,
 * 0..100 */
static int corner_cover(int i, int j, int w, int h, int r)
{
    if (r <= 0)
        return 100;
    int cx, cy; /* doubled coordinates of the corner circle's centre */
    if (i < r) cx = 2 * r;
    else if (i >= w - r) cx = 2 * (w - r);
    else return 100;
    if (j < r) cy = 2 * r;
    else if (j >= h - r) cy = 2 * (h - r);
    else return 100;
    int dx = 2 * i + 1 - cx, dy = 2 * j + 1 - cy;
    int d16 = isqrt((unsigned)(dx * dx + dy * dy) * 256);  /* 2 * distance, x16 */
    int cov = ((2 * r) * 16 - d16 + 16) * 100 / 32;
    return cov < 0 ? 0 : cov > 100 ? 100 : cov;
}

/* the colour under a screen position: the backdrop, or the background */
static unsigned under_at(struct viewport *vp, int x, int y)
{
    fb_data *backdrop = lcd_get_backdrop();
    if (backdrop)
        return FB_UNPACK_SCALAR_LCD(backdrop[FBADDR(vp->x + x, vp->y + y) - FBADDR(0, 0)]);
    return vp->bg_pattern;
}

void wheel_round_mask(struct screen *d, int x, int y, int w, int h, int r)
{
    struct viewport *vp = *d->current_viewport;
    if (r <= 0 || !vp || d->screen_type != SCREEN_MAIN || d->depth < 16)
        return;
    r = MIN(r, MIN(w, h) / 2);
    unsigned fg = d->get_foreground();
    d->set_drawmode(DRMODE_SOLID);
    for (int j = 0; j < h; j++)
    {
        if (j >= r && j < h - r)
            continue;
        for (int i = 0; i < w; i++)
        {
            if (i >= r && i < w - r)
            {   /* (a circle: every row has its own span) */
                if (2 * r < w)
                    continue;
            }
            int cov = corner_cover(i, j, w, h, r);
            if (cov >= 100)
                continue;
            int ax = vp->x + x + i, ay = vp->y + y + j;
            unsigned pic = FB_UNPACK_SCALAR_LCD(*FBADDR(ax, ay));
            d->set_foreground(wheel_blend(under_at(vp, x + i, y + j), pic, cov));
            d->drawpixel(x + i, y + j);
        }
    }
    d->set_foreground(fg);
}

void wheel_selection_part(struct screen *d, int x, int y, int w, int h,
                          unsigned top, unsigned bottom, int total_h, int offset)
{
    int r = wheel_skin_is_wheel() ? wheel_corner_radius() : 0;
    bool gel = wheel_aero_on();
    if (wheel_nocturna())
        top = bottom;   /* a flat pill in the accent colour */
    if (r <= 0)
    {
        if (gel)
            wheel_gel_part(d, x, y, w, h, top, bottom, total_h, offset, 100);
        else
            d->gradient_fillrect_part(x, y, w, h, top, bottom, total_h, offset);
        return;
    }
    /* rounded: a little margin, the corners blended into what's behind */
    struct viewport *vp = *d->current_viewport;
    const int m = 6;
    unsigned fg = d->get_foreground();
    d->set_drawmode(DRMODE_SOLID | DRMODE_INVERSEVID);
    d->fillrect(x, y, w, h);
    d->set_drawmode(DRMODE_SOLID);
    int bw = w - 2 * m;
    r = MIN(r, total_h / 2);
    for (int k = 0; k < h; k++)
    {
        int row = offset + k;
        unsigned c = gel ? wheel_gel_row(top, bottom, row, total_h, 100)
                         : wheel_blend(top, bottom, total_h > 1 ? row * 100 / (total_h - 1) : 0);
        if (row >= r && row < total_h - r)
        {
            d->set_foreground(c);
            d->hline(x + m, x + m + bw - 1, y + k);
            continue;
        }
        for (int i = 0; i < bw; i++)
        {
            int cov = (i >= r && i < bw - r) ? 100 : corner_cover(i, row, bw, total_h, r);
            if (cov <= 0)
                continue;
            d->set_foreground(cov >= 100 ? c : wheel_blend(under_at(vp, x + m + i, y + k), c, cov));
            d->drawpixel(x + m + i, y + k);
        }
    }
    d->set_foreground(fg);
}

void wheel_reflect(struct screen *d, const fb_data *src, int stride,
                   int x, int y, int w, int h, bool clear, int radius)
{
    const int gap = 2;
    struct viewport *vp = *d->current_viewport;
    if (d->screen_type != SCREEN_MAIN || !vp || d->depth < 16)
        return;
    int rows = MIN(REFLECT_ROWS, vp->height - (y + h + gap));
    rows = MIN(rows, h);
    if (rows < 6)
        return; /* no room: covers in the side pane etc. */
    int top = y + h + gap;
    unsigned fg = d->get_foreground();
    /* (blended with the backdrop or the background, never with what is on
     * the screen, so drawing it twice looks the same) */
    d->set_drawmode(DRMODE_SOLID | DRMODE_INVERSEVID);
    d->fillrect(x, top, w, rows);
    if (!clear && src)
    {
        fb_data *backdrop = lcd_get_backdrop();
        fb_data *origin = FBADDR(0, 0);
        d->set_drawmode(DRMODE_SOLID);
        for (int r = 0; r < rows; r++)
        {
            /* fades out quickly, like a cover standing on glass */
            int f = (rows - r) * 100 / rows;
            int a = 40 * f * (100 + f) / 20000;
            const fb_data *line = src + (h - 1 - r) * stride;
            int ay = vp->y + top + r;
            for (int c = 0; c < w; c++)
            {
                unsigned under = vp->bg_pattern;
                if (backdrop)
                    under = FB_UNPACK_SCALAR_LCD(backdrop[FBADDR(vp->x + x + c, ay) - origin]);
                int cov = corner_cover(c, h - 1 - r, w, h, radius);
                d->set_foreground(wheel_blend(under, FB_UNPACK_SCALAR_LCD(line[c]), a * cov / 100));
                d->drawpixel(x + c, top + r);
            }
        }
    }
    d->set_drawmode(DRMODE_SOLID);
    d->set_foreground(fg);
}

/* ------------------------------- Nocturna -------------------------------- */

/* the colour on the screen at (x, y) of the viewport (what is drawn there) */
static unsigned screen_at(struct viewport *vp, int x, int y)
{
    int ax = vp->x + x, ay = vp->y + y;
    if (ax < 0 || ay < 0 || ax >= LCD_WIDTH || ay >= LCD_HEIGHT)
        return vp->bg_pattern;
    return FB_UNPACK_SCALAR_LCD(*FBADDR(ax, ay));
}

void wheel_round_fill(struct screen *d, int x, int y, int w, int h, int r,
                      unsigned colour)
{
    struct viewport *vp = *d->current_viewport;
    if (w <= 0 || h <= 0 || !vp)
        return;
    if (d->screen_type != SCREEN_MAIN || d->depth < 16)
        r = 0;
    r = MIN(r, MIN(w, h) / 2);
    unsigned fg = d->get_foreground();
    d->set_drawmode(DRMODE_SOLID);
    d->set_foreground(colour);
    if (r <= 0)
    {
        d->fillrect(x, y, w, h);
        d->set_foreground(fg);
        return;
    }
    d->fillrect(x, y + r, w, h - 2 * r);
    for (int j = 0; j < h; j++)
    {
        if (j >= r && j < h - r)
            continue;
        int i = 0;
        while (i < w)
        {
            int cov = corner_cover(i, j, w, h, r);
            if (cov >= 100)
            {   /* the straight middle of the row in one go */
                int e = i;
                while (e < w && corner_cover(e, j, w, h, r) >= 100)
                    e++;
                d->set_foreground(colour);
                d->hline(x + i, x + e - 1, y + j);
                i = e;
                continue;
            }
            if (cov > 0)
            {
                d->set_foreground(wheel_blend(screen_at(vp, x + i, y + j), colour, cov));
                d->drawpixel(x + i, y + j);
            }
            i++;
        }
    }
    d->set_foreground(fg);
}

/* one period of a sine, x256 */
static const short sine64[64] = {
    0, 25, 50, 74, 98, 121, 142, 162, 181, 198, 213, 226, 237, 245, 251, 255,
    256, 255, 251, 245, 237, 226, 213, 198, 181, 162, 142, 121, 98, 74, 50, 25,
    0, -25, -50, -74, -98, -121, -142, -162, -181, -198, -213, -226, -237, -245, -251, -255,
    -256, -255, -251, -245, -237, -226, -213, -198, -181, -162, -142, -121, -98, -74, -50, -25,
};

#define WAVE_LEN 16   /* pixels per wave */

void wheel_wave_bar(struct screen *d, int permille, bool moving, long phase_tick)
{
    struct viewport *vp = *d->current_viewport;
    if (!vp || d->screen_type != SCREEN_MAIN || d->depth < 16)
        return;
    int w = vp->width, h = vp->height;
    unsigned fg = vp->fg_pattern, bg = vp->bg_pattern;
    unsigned rest = wheel_blend(bg, fg, 22);
    permille = MAX(0, MIN(1000, permille));
    const int knob_w = 4;
    int px = (w - knob_w) * permille / 1000;  /* where the knob starts */
    int cy16 = h * 8;                          /* centre line, x16 */
    int amp = moving ? MIN(4, h / 2 - 3) : 0;  /* flat while paused */
    const int half16 = 19;                     /* half the line's thickness, x16 */
    d->set_drawmode(DRMODE_SOLID | DRMODE_INVERSEVID);
    d->fillrect(0, 0, w, h);
    d->set_drawmode(DRMODE_SOLID);
    /* what is still to play: a straight thin line */
    if (px + knob_w + 3 < w)
    {
        d->set_foreground(rest);
        d->fillrect(px + knob_w + 3, h / 2 - 1, w - (px + knob_w + 3), 2);
    }
    /* what has played: a wave that runs while the music does */
    int phase = moving ? (int)((phase_tick * WAVE_LEN / HZ) % WAVE_LEN) : 0;
    int top = MAX(0, h / 2 - amp - 3), bottom = MIN(h, h / 2 + amp + 3);
    for (int x = 0; x < px - 2; x++)
    {
        int k = ((x + WAVE_LEN - phase) % WAVE_LEN) * 64 / WAVE_LEN;
        int yc16 = cy16 - amp * sine64[k] / 16;
        /* the slope stretches the line: a thicker vertical cut */
        int k2 = (k + 16) & 63;  /* cosine: the slope */
        int s256 = amp * sine64[k2] * 6283 / (WAVE_LEN * 1000);
        int thick16 = half16 * isqrt((unsigned)(65536 + s256 * s256)) / 256;
        for (int y = top; y < bottom; y++)
        {
            int dist = y * 16 + 8 - yc16;
            if (dist < 0)
                dist = -dist;
            int cov = (thick16 + 8 - dist) * 100 / 16;
            if (cov <= 0)
                continue;
            if (cov > 100)
                cov = 100;
            d->set_foreground(cov >= 100 ? fg : wheel_blend(bg, fg, cov));
            d->drawpixel(x, y);
        }
    }
    /* the knob: a rounded upright bar */
    wheel_round_fill(d, px, 1, knob_w, h - 2, 2, fg);
    d->set_foreground(fg);
}

/* how dark the scrim is at row j of h: from top_pct to bottom_pct, eased */
static int scrim_pct(int j, int h, int top_pct, int bottom_pct)
{
    if (h <= 1)
        return bottom_pct;
    int t = j * 1000 / (h - 1);
    int e = t * t / 1000;   /* slow at first, like a soft shadow */
    return top_pct + (bottom_pct - top_pct) * e / 1000;
}

/* a 4x4 ordered dither, so the 16-bit screen shows no bands */
static const unsigned char bayer4[16] = {
    0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5,
};

void wheel_scrim(struct screen *d, int x, int y, int w, int h,
                 int top_pct, int bottom_pct, unsigned colour)
{
    struct viewport *vp = *d->current_viewport;
    if (!vp || w <= 0 || h <= 0 || d->screen_type != SCREEN_MAIN || d->depth < 16)
        return;
    unsigned fg = d->get_foreground();
    d->set_drawmode(DRMODE_SOLID);
    int cr = RGB_UNPACK_RED(colour), cg = RGB_UNPACK_GREEN(colour),
        cb = RGB_UNPACK_BLUE(colour);
    for (int j = 0; j < h; j++)
    {
        /* in 1/16 percent steps, so the dither has something to spread */
        int a16 = scrim_pct(j, h, top_pct * 16, bottom_pct * 16);
        if (a16 <= 0)
            continue;
        for (int i = 0; i < w; i++)
        {
            unsigned c = screen_at(vp, x + i, y + j);
            int r = RGB_UNPACK_RED(c), g = RGB_UNPACK_GREEN(c), b = RGB_UNPACK_BLUE(c);
            int dith = bayer4[((y + j) & 3) * 4 + ((x + i) & 3)] - 8;  /* -8..7 */
            r += ((cr - r) * a16 + dith * 50) / 1600;
            g += ((cg - g) * a16 + dith * 50) / 1600;
            b += ((cb - b) * a16 + dith * 50) / 1600;
            r = MAX(0, MIN(255, r)); g = MAX(0, MIN(255, g)); b = MAX(0, MIN(255, b));
            d->set_foreground(LCD_RGBPACK(r, g, b));
            d->drawpixel(x + i, y + j);
        }
    }
    d->set_foreground(fg);
}

#ifndef __PCTOOL__
/* text centred at y, cut with an ellipsis to fit max_w */
static void centred_text(struct screen *d, int cx, int y, int max_w, const char *text)
{
    char buf[200];
    int tw, th;
    strlcpy(buf, text, sizeof(buf));
    d->getstringsize((unsigned char *)buf, &tw, &th);
    if (tw > max_w)
    {
        int n = utf8length((unsigned char *)buf);
        while (n > 1)
        {
            n--;
            int cut = utf8seek((unsigned char *)buf, n);
            strlcpy(buf + cut, "\xe2\x80\xa6", sizeof(buf) - cut);  /* "..." */
            d->getstringsize((unsigned char *)buf, &tw, &th);
            if (tw <= max_w)
                break;
        }
    }
    d->putsxy(cx - tw / 2, y, (unsigned char *)buf);
}

void wheel_cover_overlay(struct screen *d, int x, int y, int w, int h,
                         int top_pct, int bottom_pct)
{
    struct viewport *vp = *d->current_viewport;
    if (!vp || d->screen_type != SCREEN_MAIN || d->depth < 16)
        return;
    unsigned band = vp->bg_pattern;
    /* fade the bottom of the cover into the colour of the bar under it */
    int sh = h * 55 / 100;
    if (bottom_pct)
        wheel_scrim(d, x, y + h - sh, w, sh, 0, bottom_pct, band);
    if (top_pct)
        wheel_scrim(d, x, y, w, MIN(h / 4, 72), top_pct, 0, band);

    struct mp3entry *id3 = audio_current_track();
    if (!id3)
        return;
    const char *title = id3->title;
    if (!title || !*title)
    {
        title = strrchr(id3->path, '/');
        title = title ? title + 1 : "";
    }
    const char *artist = id3->artist && *id3->artist ? id3->artist :
                         id3->albumartist && *id3->albumartist ? id3->albumartist : "";
    int old_font = vp->font;
    unsigned fg = d->get_foreground();
    int title_font = vp->font, small_font = d->getuifont();
    int th = font_get(title_font)->height, ah = font_get(small_font)->height;
    int cx = x + w / 2, max_w = w - 48;
    int ay = y + h - 10 - ah;
    int ty = (*artist ? ay : y + h - 10) - th + 2;
    d->set_drawmode(DRMODE_FG);
    d->setfont(title_font);
    d->set_foreground(LCD_RGBPACK(255, 255, 255));
    centred_text(d, cx, ty, max_w, title);
    if (*artist)
    {
        d->setfont(small_font);
        d->set_foreground(wheel_blend(band, LCD_RGBPACK(255, 255, 255), 78));
        centred_text(d, cx, ay, max_w, artist);
    }
    d->setfont(old_font);
    d->set_drawmode(DRMODE_SOLID);
    d->set_foreground(fg);
}
#endif

void wheel_selection(struct screen *d, int x, int y, int w, int h)
{
    wheel_selection_part(d, x, y, w, h, global_settings.lss_color,
                         global_settings.lse_color, h, 0);
}

void wheel_top_bar(struct screen *d, int w, int h, unsigned *text)
{
    unsigned bg, fg;
#if (CONFIG_PLATFORM & PLATFORM_HOSTED)
    wheel_palette_bar(&bg, &fg);
#else
    bg = LCD_RGBPACK(0xf7, 0xf7, 0xf9);
    fg = LCD_RGBPACK(0x14, 0x14, 0x16);
#endif
    if (wheel_aero_on())
        wheel_gel_rect(d, 0, 0, w, h - 1, bg, bg, wheel_gel_strength_for(bg, fg));
    else
    {
        d->set_foreground(bg);
        d->fillrect(0, 0, w, h - 1);
    }
    d->set_foreground(wheel_blend(bg, fg, 16));
    d->hline(0, w - 1, h - 1);
    if (text)
        *text = fg;
}
#endif /* HAVE_LCD_COLOR */
