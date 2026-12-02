#ifndef FONT_H
#define FONT_H

#include <stdint.h>

/* Ladne czcionki (DejaVu Sans) z polskimi literami i wygladzanymi
 * krawedziami - dla przegladarki i okien. Terminal dalej uzywa czcionki
 * VGA 8x16. Tekst podajemy w UTF-8 (tak jak na stronach WWW).
 * Kazdy znak ma wlasna szerokosc ("i" jest wezsze niz "m"). */

/* Numer czcionki = indeks w font_faces. Pierwsze szesc ma stale nazwy
 * (uzywaja ich okna systemu); reszte (inne rozmiary, gruba kursywa)
 * wybiera font_pick(). */
enum { FONT_SMALL, FONT_REGULAR, FONT_BOLD, FONT_ITALIC, FONT_H2, FONT_H1 };

struct font_glyph {
    uint16_t cp;                /* kod znaku (Unicode) */
    int8_t xoff;                /* przesuniecie bitmapy wzgledem pozycji pisania */
    uint8_t yoff, w, h;         /* yoff - od gory linii */
    uint16_t adv16;             /* o ile przesunac sie do nastepnego znaku (w 1/16 piksela) */
    uint32_t off;               /* poczatek bitmapy w tablicy alpha */
};

struct font_kern {
    uint16_t pair;              /* (lewy znak << 8) | prawy znak, tylko ASCII */
    int16_t k;                  /* poprawka odstepu w 1/1000 rozmiaru czcionki */
};

struct font_face {
    uint8_t height, ascent;     /* wysokosc linii i czesc nad linia bazowa */
    uint8_t px, style;          /* rozmiar w pikselach; styl: 1 = gruba, 2 = kursywa (bity) */
    uint16_t count;
    const struct font_glyph *glyphs;   /* posortowane po kodzie znaku */
    const uint8_t *alpha;       /* przezroczystosc pikseli 0-15, dwa piksele w bajcie,
                                   kazdy wiersz zaczyna sie od nowego bajtu */
    const struct font_kern *kern;      /* posortowane po pair */
    uint16_t kern_count;
};

extern const struct font_face font_faces[];             /* src/font_data.c */
extern const int font_face_count;

/* Rodziny krojow (font-family z CSS) */
enum { FAM_SANS, FAM_SERIF, FAM_MONO };

/* Najlepsza czcionka dla rozmiaru z CSS (w pikselach), grubosci/kursywy i rodziny */
int font_pick(int px, int bold, int italic, int family);
/* Rozpakowana bitmapa znaku: w*h bajtow przezroczystosci 0-255 (bufor
 * wspolny - wazny do nastepnego wywolania) */
const uint8_t *font_glyph_alpha(int font, const struct font_glyph *g);

int font_height(int font);
int font_ascent(int font);
/* Szerokosc tekstu w pikselach (len bajtow UTF-8) */
int font_width(int font, const char *utf8, unsigned len);
/* Rysuje tekst: (x, y) = lewy gorny rog linii. Zwraca szerokosc. */
int font_draw(int font, int x, int y, const char *utf8, unsigned len, uint32_t color);
/* Bitmapa jednego znaku (z zastepstwem: litera bez ogonka albo "?") - dla <canvas> */
const struct font_glyph *font_glyph(int font, uint32_t cp);
/* Ile bajtow tekstu miesci sie w max_w pikselach (do obcinania) */
unsigned font_fit(int font, const char *utf8, unsigned len, int max_w);

#endif
