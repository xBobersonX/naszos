/* Rysowanie ladnych czcionek - patrz font.h. Kazdy znak to mala bitmapa
 * z przezroczystoscia; kladziemy ja na tlo funkcja gfx_alpha_mask. */

#include "font.h"
#include "gfx.h"
#include "utf8.h"

static const struct font_glyph *find(const struct font_face *f, uint32_t cp)
{
    int lo = 0, hi = f->count - 1;
    while (lo <= hi) {                         /* znaki posortowane - szukanie polowkowe */
        int mid = (lo + hi) / 2;
        if (f->glyphs[mid].cp == cp)
            return &f->glyphs[mid];
        if (f->glyphs[mid].cp < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return 0;
}

static const struct font_glyph *glyph(const struct font_face *f, uint32_t cp)
{
    const struct font_glyph *g = find(f, cp);
    if (!g && cp >= 0x80) {                    /* nie ma - moze chociaz litera bez ogonka */
        char a = unicode_to_ascii(cp);
        g = a ? find(f, (uint8_t)a) : 0;
    }
    return g ? g : find(f, '?');
}

const struct font_glyph *font_glyph(int font, uint32_t cp) { return glyph(&font_faces[font], cp); }

int font_height(int font) { return font_faces[font].height; }
int font_ascent(int font) { return font_faces[font].ascent; }

extern const uint8_t font_pick_table[12][49];          /* src/font_data.c */

int font_pick(int px, int bold, int italic, int family)
{
    if (px < 0)
        px = 0;
    if (px > 48)
        px = 48;
    if (family < FAM_SANS || family > FAM_MONO)
        family = FAM_SANS;
    return font_pick_table[family * 4 + (bold ? 1 : 0) + (italic ? 2 : 0)][px];
}

/* Kerning: o ile (w 1/16 piksela) dosunac znak b do a, np. "AV" */
static int kern16(const struct font_face *f, uint32_t a, uint32_t b)
{
    if (a < 33 || a > 126 || b < 33 || b > 126)
        return 0;
    uint16_t key = (uint16_t)(a << 8 | b);
    int lo = 0, hi = f->kern_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (f->kern[mid].pair == key) {
            int k = f->kern[mid].k * f->px * 16;           /* 1/1000 em -> 1/16 piksela */
            return k >= 0 ? (k + 500) / 1000 : -((-k + 500) / 1000);
        }
        if (f->kern[mid].pair < key)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return 0;
}

static uint8_t unpacked[96 * 96];

const uint8_t *font_glyph_alpha(int font, const struct font_glyph *g)
{
    const uint8_t *src = font_faces[font].alpha + g->off;
    if (g->w * g->h > (int)sizeof(unpacked))
        return 0;
    uint8_t *d = unpacked;
    for (int y = 0; y < g->h; y++) {
        for (int x = 0; x < g->w; x++) {
            uint8_t v = x & 1 ? src[x >> 1] >> 4 : src[x >> 1] & 15;
            *d++ = (uint8_t)(v * 17);                       /* 0-15 -> 0-255 */
        }
        src += (g->w + 1) / 2;
    }
    return unpacked;
}

/* Przejscie przez tekst z pozycja pisania w 1/16 piksela (ladniejsze odstepy
 * niz zaokraglanie kazdej litery) i kerningiem. Zwraca szerokosc w pikselach.
 * draw = 1: rysuje; max_w >= 0: zatrzymuje sie przed znakiem, ktory sie nie
 * miesci (*fit = ile bajtow sie zmiescilo). */
static int run(int font, int x, int y, const char *utf8, unsigned len, uint32_t color,
               int draw, int max_w, unsigned *fit)
{
    const struct font_face *f = &font_faces[font];
    const char *s = utf8, *end = utf8 + len;
    int pen = 0;
    uint32_t prev = 0;
    while (s < end) {
        const char *before = s;
        uint32_t cp = utf8_next(&s, end);
        const struct font_glyph *g = glyph(f, cp);
        if (!g)
            continue;
        int p = pen + kern16(f, prev, cp);
        prev = cp;
        if (max_w >= 0 && (p + g->adv16 + 8) / 16 > max_w) {
            *fit = (unsigned)(before - utf8);
            return (pen + 8) / 16;
        }
        if (draw && g->w) {
            const uint8_t *a = font_glyph_alpha(font, g);
            if (a)
                gfx_alpha_mask(x + (p + 8) / 16 + g->xoff, y + g->yoff, g->w, g->h, a, color);
        }
        pen = p + g->adv16;
    }
    if (fit)
        *fit = len;
    return (pen + 8) / 16;
}

int font_width(int font, const char *utf8, unsigned len)
{
    return run(font, 0, 0, utf8, len, 0, 0, -1, 0);
}

int font_draw(int font, int x, int y, const char *utf8, unsigned len, uint32_t color)
{
    return run(font, x, y, utf8, len, color, 1, -1, 0);
}

unsigned font_fit(int font, const char *utf8, unsigned len, int max_w)
{
    unsigned fit = len;
    run(font, 0, 0, utf8, len, 0, 0, max_w < 0 ? 0 : max_w, &fit);
    return fit;
}
