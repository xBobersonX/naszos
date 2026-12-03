/* Ikony rysowane w kodzie. Kazda powstaje raz na duzym plotnie 192x192 (bez
 * wygladzania), a potem jest zmniejszana do 16-48 px. Usrednianie pikseli przy
 * zmniejszaniu daje gladkie krawedzie. Gotowe obrazki zostaja w pamieci. */

#include "icons.h"
#include "gfx.h"
#include "font.h"
#include "heap.h"
#include "rtc.h"
#include "string.h"

#define N 192

static uint32_t *cv;                     /* plotno N x N, piksele 0xAARRGGBB */
static uint32_t alpha = 255;             /* przezroczystosc nastepnych ksztaltow */

static void put(int x, int y, uint32_t c)
{
    if (x < 0 || y < 0 || x >= N || y >= N)
        return;
    uint32_t *p = &cv[y * N + x], d = *p, da = d >> 24;
    if (alpha == 255 || !da) {
        *p = alpha << 24 | c;
        return;
    }
    uint32_t oa = alpha + da * (255 - alpha) / 255;
    *p = oa << 24 | gfx_mix(d & 0xFFFFFF, c, (int)alpha, (int)oa);
}

static uint32_t shade(uint32_t top, uint32_t bot, int i, int n)
{
    return gfx_mix(top, bot, i, n > 1 ? n - 1 : 1);
}

/* Prostokat z zaokraglonymi rogami i gradientem */
static void box(int x, int y, int w, int h, int r, uint32_t top, uint32_t bot)
{
    for (int j = 0; j < h; j++) {
        uint32_t c = shade(top, bot, j, h);
        int dy = j < r ? r - j : j >= h - r ? j - (h - r - 1) : 0;
        for (int i = 0; i < w; i++) {
            int dx = i < r ? r - i : i >= w - r ? i - (w - r - 1) : 0;
            if (dx * dx + dy * dy <= r * r || !dx || !dy)
                put(x + i, y + j, c);
        }
    }
}

static void oval(int cx, int cy, int rx, int ry, uint32_t top, uint32_t bot)
{
    for (int j = -ry; j <= ry; j++)
        for (int i = -rx; i <= rx; i++)
            if ((int64_t)i * i * ry * ry + (int64_t)j * j * rx * rx <= (int64_t)rx * rx * ry * ry)
                put(cx + i, cy + j, shade(top, bot, j + ry, 2 * ry + 1));
}

static void ring(int cx, int cy, int rx, int ry, int t, uint32_t c)
{
    int ix = rx - t, iy = ry - t;
    for (int j = -ry; j <= ry; j++)
        for (int i = -rx; i <= rx; i++)
            if ((int64_t)i * i * ry * ry + (int64_t)j * j * rx * rx <= (int64_t)rx * rx * ry * ry &&
                (ix <= 0 || iy <= 0 ||
                 (int64_t)i * i * iy * iy + (int64_t)j * j * ix * ix > (int64_t)ix * ix * iy * iy))
                put(cx + i, cy + j, c);
}

/* Gruba kreska z okraglymi koncami (r = polowa grubosci) */
static void line(int x0, int y0, int x1, int y1, int r, uint32_t c)
{
    int dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    int ax = (x0 < x1 ? x0 : x1) - r, bx = (x0 > x1 ? x0 : x1) + r;
    int ay = (y0 < y1 ? y0 : y1) - r, by = (y0 > y1 ? y0 : y1) + r;
    for (int y = ay; y <= by; y++)
        for (int x = ax; x <= bx; x++) {
            int px = x - x0, py = y - y0, dot = px * dx + py * dy;
            int64_t cr = (int64_t)px * dy - (int64_t)py * dx;
            int in;
            if (dot <= 0)
                in = px * px + py * py <= r * r;
            else if (dot >= len2)
                in = (x - x1) * (x - x1) + (y - y1) * (y - y1) <= r * r;
            else
                in = cr * cr <= (int64_t)r * r * len2;
            if (in)
                put(x, y, c);
        }
}

static void triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t c)
{
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            int a = (x1 - x0) * (y - y0) - (y1 - y0) * (x - x0);
            int b = (x2 - x1) * (y - y1) - (y2 - y1) * (x - x1);
            int d = (x0 - x2) * (y - y2) - (y0 - y2) * (x - x2);
            if ((a >= 0 && b >= 0 && d >= 0) || (a <= 0 && b <= 0 && d <= 0))
                put(x, y, c);
        }
}

static void shadow(int cx, int cy, int rx, int ry)
{
    alpha = 28;
    for (int k = 0; k < 4; k++)
        oval(cx, cy, rx - k * 5, ry - k * 2, 0x000000, 0x000000);
    alpha = 255;
}

/* Kolorowy kafelek z polyskiem - tlo ikon systemowych */
static void tile(uint32_t top, uint32_t bot)
{
    shadow(96, 176, 80, 12);
    box(12, 10, 168, 168, 40, gfx_mix(bot, 0x000000, 1, 3), gfx_mix(bot, 0x000000, 1, 2));
    box(18, 16, 156, 156, 35, top, bot);
    alpha = 60;
    box(26, 22, 140, 62, 30, 0xFFFFFF, 0xFFFFFF);
    alpha = 255;
}

static void person(int x, int y, uint32_t top, uint32_t bot)
{
    uint32_t edge = gfx_mix(bot, 0x000000, 1, 3);
    box(x - 44, y + 34, 88, 72, 34, edge, edge);
    box(x - 38, y + 40, 76, 60, 28, top, bot);
    oval(x, y, 33, 35, 0x8A4B2A, 0x8A4B2A);
    oval(x, y, 28, 30, 0xFFE0BD, 0xE8A878);
}

static void paint(int icon)
{
    switch (icon) {
    case ICON_TERMINAL:
        shadow(96, 170, 88, 12);
        box(6, 18, 180, 150, 20, 0x94A3B8, 0x475569);
        box(14, 26, 164, 134, 14, 0x23324D, 0x0B1220);
        box(14, 26, 164, 24, 12, 0x2DD4BF, 0x0F766E);
        line(38, 76, 66, 100, 7, 0x86EFAC);
        line(66, 100, 38, 124, 7, 0x86EFAC);
        line(84, 126, 122, 126, 7, 0xF8FAFC);
        break;
    case ICON_BROWSER:
        shadow(96, 178, 70, 11);
        oval(96, 92, 84, 84, 0x1E3A8A, 0x172554);
        oval(96, 92, 78, 78, 0x67D3FF, 0x1D4ED8);
        oval(68, 62, 30, 22, 0x86EFAC, 0x22C55E);          /* lady */
        oval(84, 84, 17, 18, 0x4ADE80, 0x16A34A);
        oval(124, 116, 25, 30, 0x4ADE80, 0x15803D);
        oval(138, 62, 16, 12, 0x86EFAC, 0x22C55E);
        oval(62, 136, 16, 9, 0x22C55E, 0x15803D);
        alpha = 120;
        ring(96, 92, 78, 78, 4, 0xFFFFFF);
        ring(96, 92, 36, 78, 4, 0xFFFFFF);
        box(18, 90, 156, 4, 0, 0xFFFFFF, 0xFFFFFF);
        alpha = 80;
        oval(72, 44, 36, 20, 0xFFFFFF, 0xFFFFFF);
        alpha = 255;
        break;
    case ICON_FILES:
        shadow(96, 172, 88, 11);
        box(12, 30, 78, 60, 14, 0xC2570C, 0xC2570C);       /* zakladka */
        box(12, 46, 168, 118, 14, 0xC2570C, 0x9A3412);
        box(18, 36, 66, 50, 10, 0xFDBA74, 0xFB923C);
        box(18, 52, 156, 106, 10, 0xFDBA74, 0xEA7317);
        box(34, 44, 124, 80, 6, 0xFFFFFF, 0xDCE7F5);       /* kartka */
        box(48, 58, 84, 6, 3, 0x93B4DC, 0x93B4DC);
        box(6, 78, 180, 90, 14, 0xB45309, 0x9A3412);
        box(12, 84, 168, 78, 10, 0xFFD98A, 0xF59E0B);
        break;
    case ICON_SNAKE:
        tile(0x2F9E66, 0x0B4A35);
        line(46, 138, 104, 138, 16, 0x14532D);             /* cialo */
        line(104, 138, 104, 96, 16, 0x14532D);
        line(104, 96, 58, 96, 16, 0x14532D);
        line(58, 96, 58, 58, 16, 0x14532D);
        line(58, 58, 92, 58, 16, 0x14532D);
        line(46, 138, 104, 138, 11, 0x4ADE80);
        line(104, 138, 104, 96, 11, 0x6EE787);
        line(104, 96, 58, 96, 11, 0x86EF9C);
        line(58, 96, 58, 58, 11, 0xA3F3A0);
        line(58, 58, 92, 58, 11, 0xBEF264);
        oval(98, 58, 19, 17, 0xD9F99D, 0x84CC16);
        oval(104, 52, 5, 6, 0x111827, 0x111827);
        oval(142, 112, 16, 16, 0xFF8A80, 0xC81E1E);        /* jablko */
        line(143, 98, 149, 88, 3, 0x3F2A14);
        break;
    case ICON_PIANO:
        shadow(96, 170, 88, 11);
        box(6, 30, 180, 136, 18, 0x7F1D4E, 0x4A0D2B);
        box(14, 38, 164, 40, 12, 0xF472B6, 0xA21458);
        box(16, 76, 160, 82, 8, 0x1F2937, 0x1F2937);
        for (int k = 0; k < 5; k++)
            box(18 + k * 32, 76, 28, 80, 5, 0xFFFFFF, 0xD5DCE8);
        for (int k = 0; k < 4; k++)
            if (k != 2)
                box(38 + k * 32, 72, 20, 50, 4, 0x374151, 0x05070B);
        break;
    case ICON_CALENDAR:                                    /* numer dnia dorysowuje icon_draw */
        shadow(96, 178, 74, 10);
        box(18, 18, 156, 158, 18, 0x7C8CA5, 0x56657D);
        box(24, 24, 144, 146, 13, 0xFFFFFF, 0xE2EAF5);
        box(24, 24, 144, 42, 13, 0xFB7185, 0xBE123C);
        box(24, 52, 144, 14, 0, 0xD0244D, 0xBE123C);
        for (int k = 0; k < 2; k++)
            line(62 + k * 68, 10, 62 + k * 68, 38, 7, 0x475569);
        break;
    case ICON_SETTINGS: {                                  /* zebatka z pomaranczowym srodkiem */
        static const int8_t dir[8][2] = { {0,-76}, {54,-54}, {76,0}, {54,54}, {0,76}, {-54,54}, {-76,0}, {-54,-54} };
        shadow(96, 178, 66, 10);
        for (int k = 0; k < 8; k++)
            line(96, 92, 96 + dir[k][0], 92 + dir[k][1], 18, 0x334155);
        oval(96, 92, 66, 66, 0x334155, 0x334155);
        for (int k = 0; k < 8; k++)
            line(96, 92, 96 + dir[k][0], 92 + dir[k][1], 12, 0x9FB3CE);
        oval(96, 92, 60, 60, 0xE2ECF9, 0x7188A8);
        oval(96, 92, 32, 32, 0x334155, 0x334155);
        oval(96, 92, 26, 26, 0xFFC46B, 0xE8590C);
        break;
    }
    case ICON_ACCOUNTS:
        shadow(96, 176, 84, 10);
        person(128, 50, 0xFDBA74, 0xD9480F);
        person(70, 66, 0x7DD3FC, 0x1D4ED8);
        break;
    case ICON_ABOUT:
        tile(0x5EEAD4, 0x0F5F7A);
        oval(96, 56, 12, 12, 0xFFFFFF, 0xFFFFFF);
        line(96, 88, 96, 136, 11, 0xFFFFFF);
        break;
    case ICON_TEXT_MODE:
        tile(0x64748B, 0x1E293B);
        for (int k = 0; k < 4; k++)
            line(48, 56 + k * 27, k == 3 ? 84 : 144 - k % 2 * 30, 56 + k * 27, 7, k ? 0xDCE6F5 : 0xFACC15);
        break;
    case ICON_LOGOUT:                                      /* drzwi i strzalka */
        tile(0xFCD34D, 0xC2570C);
        box(46, 44, 56, 104, 8, 0xFFFFFF, 0xFFFFFF);
        box(58, 56, 44, 80, 2, 0xB45309, 0x9A3412);
        line(84, 96, 136, 96, 8, 0xFFFFFF);
        triangle(126, 70, 126, 122, 158, 96, 0xFFFFFF);
        break;
    case ICON_REBOOT:
        tile(0x86EFAC, 0x15803D);
        ring(96, 96, 48, 48, 15, 0xFFFFFF);
        triangle(96, 96, 190, 96, 160, 20, 0x3FB56B);      /* przerwa w kolku */
        triangle(112, 84, 164, 84, 138, 48, 0xFFFFFF);
        break;
    case ICON_SHUTDOWN:
        tile(0xFCA5A5, 0xB91C1C);
        ring(96, 102, 48, 48, 14, 0xFFFFFF);
        line(96, 48, 96, 92, 18, 0xE46565);
        line(96, 48, 96, 94, 8, 0xFFFFFF);
        break;
    case ICON_PAGE:
        box(30, 8, 132, 176, 12, 0x8494AB, 0x64748B);
        box(38, 16, 116, 160, 7, 0xFFFFFF, 0xE2EAF5);
        for (int k = 0; k < 4; k++)
            box(54, 46 + k * 30, k == 3 ? 50 : 84, 10, 4, 0x7FA3D1, 0x7FA3D1);
        break;
    case ICON_PROGRAM:
        box(8, 20, 176, 152, 18, 0x1E3A6E, 0x1E3A6E);
        box(16, 28, 160, 136, 12, 0xFFFFFF, 0xDCE7F5);
        box(16, 28, 160, 34, 12, 0xFB9A28, 0xD9480F);
        line(46, 88, 72, 108, 8, 0x0F766E);
        line(72, 108, 46, 128, 8, 0x0F766E);
        line(96, 130, 134, 130, 8, 0x0F766E);
        break;
    }
}

static const uint8_t sizes[4] = { 16, 24, 32, 48 };
static uint32_t *cache[ICON_TOTAL][4];

static uint32_t *render(int icon, int size)
{
    uint32_t *out = kmalloc((size_t)(size * size) * 4);
    cv = kzalloc(N * N * 4);
    if (!out || !cv) {
        kfree(out);
        kfree(cv);
        return 0;
    }
    alpha = 255;
    paint(icon);
    int f = N / size;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            uint32_t a = 0, r = 0, g = 0, b = 0;
            for (int j = 0; j < f; j++)
                for (int i = 0; i < f; i++) {
                    uint32_t p = cv[(y * f + j) * N + x * f + i], k = p >> 24;
                    a += k;
                    r += (p >> 16 & 255) * k;
                    g += (p >> 8 & 255) * k;
                    b += (p & 255) * k;
                }
            out[y * size + x] = !a ? 0 : a / (uint32_t)(f * f) << 24 | r / a << 16 | g / a << 8 | b / a;
        }
    kfree(cv);
    return out;
}

void icon_draw(int icon, int x, int y, int size)
{
    struct rect seen = { x, y, size, size };
    if (icon <= ICON_NONE || icon >= ICON_TOTAL || !gfx_clip_rect(&seen.x, &seen.y, &seen.w, &seen.h))
        return;
    int s = 0;
    while (s < 3 && sizes[s] < size)
        s++;
    if (!cache[icon][s])
        cache[icon][s] = render(icon, sizes[s]);
    if (!cache[icon][s])
        return;
    gfx_blit_alpha(x, y, size, size, cache[icon][s], sizes[s], sizes[s]);
    if (icon == ICON_CALENDAR) {                           /* dzisiejszy dzien */
        struct rtc_time t;
        char day[4];
        rtc_read(&t);
        ksnprintf(day, sizeof(day), "%u", t.day);
        int f = font_pick(size >= 48 ? 22 : size >= 32 ? 14 : 10, 1, 0, FAM_SANS);
        if (size >= 24)
            font_draw(f, x + (size - font_width(f, day, (unsigned)strlen(day))) / 2,
                      y + size * 61 / 100 - font_height(f) / 2, day, (unsigned)strlen(day), 0x1E293B);
    }
}
