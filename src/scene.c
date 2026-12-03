/* Tapety NaszOS: gory nad jeziorem z zorza polarna albo sloncem. Obraz liczymy
 * w kodzie z kilku kolorow (struct wallpaper) - bez plikow graficznych i bez
 * liczb zmiennoprzecinkowych. Te same wzory rysuja pulpit i miniaturki. */

#include "gui.h"
#include "gfx.h"
#include "heap.h"

/* Sinus: kat w 1/16 stopnia, wynik -4096..4096 (przyblizenie Bhaskary) */
static int sin16(int a)
{
    a %= 5760;
    if (a < 0)
        a += 5760;
    int neg = a >= 2880;
    if (neg)
        a -= 2880;
    int64_t p = (int64_t)a * (2880 - a);
    int v = (int)(4 * p * 4096 / ((int64_t)40500 * 256 - p));
    return neg ? -v : v;
}

static void blend(uint32_t *p, uint32_t c, int a)        /* a: 0..256 */
{
    if (a > 0)
        *p = gfx_mix(*p, c, a > 256 ? 256 : a, 256);
}

static void sky(uint32_t *px, int w, int hor, const struct wallpaper *wp)
{
    for (int y = 0; y < hor; y++) {
        int t = y * 1000 / hor;
        uint32_t c = t < 550 ? gfx_mix(wp->top, wp->mid, t, 550) : gfx_mix(wp->mid, wp->bottom, t - 550, 450);
        for (int x = 0; x < w; x++)
            px[y * w + x] = c;
    }
}

static void stars(uint32_t *px, int w, int hor)
{
    uint32_t seed = 12345;
    int big = w >= 640;
    for (int i = 0; i < (big ? 170 : 25); i++) {
        seed = seed * 1103515245 + 12345;
        int x = (int)(seed >> 8) % w;
        seed = seed * 1103515245 + 12345;
        int y = (int)(seed >> 8) % (hor * 6 / 10);
        int a = 60 + (int)(seed >> 4 & 127);
        if (x >= w - 1)
            continue;
        uint32_t *p = &px[y * w + x];
        blend(p, 0xFFFFFF, a);
        if (big && i % 5 == 0) {                         /* jasniejsza gwiazda 2x2 */
            blend(p + 1, 0xFFFFFF, a);
            blend(p + w, 0xFFFFFF, a);
            blend(p + w + 1, 0xFFFFFF, a);
        }
    }
}

static void aurora(uint32_t *px, int w, int hor, const struct wallpaper *wp)
{
    for (int k = 0; k < 3; k++) {
        for (int x = 0; x < w; x++) {
            int ph = x * 5760 / w;
            int cy = hor * (44 + k * 14) / 100 + sin16(ph * 5 / 4 + k * 1500) * (hor / 9) / 4096 +
                     sin16(ph * 3 + k * 2100) * (hor / 28) / 4096;
            int len = hor * (40 - k * 6) / 100 + sin16(ph * 7 + k * 900) * (hor / 16) / 4096;
            int edge = hor / 24 + 1;
            int power = 120 + sin16(ph * 2 + k * 1900) * 50 / 4096 + sin16(ph * 23 + k * 700) * 16 / 4096;
            for (int y = cy - len; y < cy + edge; y++) {
                if (y < 0 || y >= hor)
                    continue;
                int f = y <= cy ? 256 - (cy - y) * 256 / len : 256 - (y - cy) * 256 / edge;
                uint32_t c = y <= cy ? gfx_mix(wp->glow1, wp->glow2, cy - y, len) : wp->glow1;
                blend(&px[y * w + x], c, (f * f >> 8) * power >> 8);
            }
        }
    }
}

static void sun(uint32_t *px, int w, int h, int hor, const struct wallpaper *wp)
{
    int cx = w * 68 / 100, cy = hor * 70 / 100, r = h * 8 / 100 + 1, R = h * 55 / 100;
    int64_t R2 = (int64_t)R * R, r2 = (int64_t)r * r;
    for (int y = 0; y < hor; y++)
        for (int x = cx - R > 0 ? cx - R : 0; x < w && x < cx + R; x++) {
            int64_t d2 = (int64_t)(x - cx) * (x - cx) + (int64_t)(y - cy) * (y - cy);
            if (d2 >= R2)
                continue;
            int q = (int)((R2 - d2) * 256 / R2);
            blend(&px[y * w + x], wp->glow1, (q * q >> 8) * q * 150 >> 16);
            int a = (int)((r2 - d2) * 128 / r) + 128;    /* tarcza z gladkim brzegiem */
            blend(&px[y * w + x], wp->glow2, a);
        }
}

/* Wysokosc "zebow" gor: |x mod 2p - p|, wynik 0..4096 */
static int peak(int x, int p)
{
    x = (x % (2 * p) + 2 * p) % (2 * p) - p;
    return (x < 0 ? -x : x) * 4096 / p;
}

static void mountains(uint32_t *px, int w, int h, int hor, const struct wallpaper *wp)
{
    for (int k = 0; k < 3; k++) {
        uint32_t c = gfx_mix(wp->bottom, wp->hills, 45 + k * 25, 100);
        for (int x = 0; x < w; x++) {
            int ph = x * 5760 / w, v;                    /* wysokosc w 1/16 piksela */
            if (k == 0)
                v = 10 * 4096 + peak(ph + 300, 700) * 11 + peak(ph, 260) * 4 + peak(ph + 90, 97);
            else if (k == 1)
                v = 8 * 4096 + sin16(ph * 5 / 4 + 3000) * 6 + peak(ph + 500, 430) * 4 + peak(ph, 141);
            else
                v = 4 * 4096 + sin16(ph + 900) * 4 + sin16(ph * 3 + 400) + sin16(ph * 11) / 5;
            int hh = (int)((int64_t)v * h * 16 / 100 / 4096);
            int top = hor - (hh + 15) / 16, n = hor - top;
            for (int y = top < 0 ? 0 : top; y < hor; y++) {
                uint32_t mist = gfx_mix(c, wp->bottom, (y - top) * 30, 100 * n);   /* mgla przy wodzie */
                blend(&px[y * w + x], mist, y == top && hh % 16 ? hh % 16 * 16 : 256);
            }
        }
    }
}

static void lake(uint32_t *px, int w, int h, int hor, const struct wallpaper *wp)
{
    uint32_t deep = gfx_mix(wp->hills, wp->top, 1, 2);
    int n = h - hor;
    for (int y = hor; y < h; y++) {
        int d = y - hor, src = hor - 1 - d * 3 / 2;
        if (src < 0)
            src = 0;
        int wave = sin16(5760 * 9 * d / (n + d)) * (d / 10 + 1) / 4096 * w / 1280;   /* zmarszczki */
        int a = 22 + d * 45 / n + (sin16(d * 5760 * 14 / (n + 2 * d)) > 3000 ? -8 : 0);
        for (int x = 0; x < w; x++) {
            int sx = x + wave;
            sx = sx < 0 ? 0 : sx >= w ? w - 1 : sx;
            px[y * w + x] = gfx_mix(px[src * w + sx], deep, a, 100);
        }
    }
}

static void render(uint32_t *px, int w, int h, const struct wallpaper *wp)
{
    int hor = h * 74 / 100;
    sky(px, w, hor, wp);
    if (wp->sun) {
        sun(px, w, h, hor, wp);
    } else {
        stars(px, w, hor);
        aurora(px, w, hor, wp);
    }
    mountains(px, w, h, hor, wp);
    lake(px, w, h, hor, wp);
}

void wallpaper_draw(int index)
{
    static uint32_t *full;                               /* ostatnio policzona duza tapeta */
    static int full_index = -1, full_w, full_h;
    int w = gfx_width(), h = gfx_height();
    if (full && (full_w != w || full_h != h)) {
        kfree(full);
        full = 0;
    }
    if (!full) {
        full = kmalloc((size_t)w * (size_t)h * 4);
        full_index = -1;
        full_w = w;
        full_h = h;
    }
    if (!full) {                                         /* malo pamieci - sam gradient */
        gfx_gradient(0, 0, w, h, gui_wallpapers[index].top, gui_wallpapers[index].bottom);
        return;
    }
    if (full_index != index)
        render(full, w, h, &gui_wallpapers[index]);
    full_index = index;
    gfx_blit(0, 0, w, h, full);
}

void wallpaper_preview(int index, struct rect r)
{
    static uint32_t *small[GUI_WALLPAPERS];
    if (!small[index]) {
        small[index] = kmalloc(WALLPAPER_PREVIEW_W * WALLPAPER_PREVIEW_H * 4);
        if (!small[index])
            return;
        render(small[index], WALLPAPER_PREVIEW_W, WALLPAPER_PREVIEW_H, &gui_wallpapers[index]);
    }
    gfx_blit_scaled(r.x, r.y, r.w, r.h, small[index], WALLPAPER_PREVIEW_W, WALLPAPER_PREVIEW_H);
}
