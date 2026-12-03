#ifndef THEME_H
#define THEME_H

#include "gfx.h"
#include "font.h"

/* Motyw pulpitu: WSZYSTKIE kolory i wymiary ramek okien i paska zadan w jednym
 * miejscu. Nowy motyw = nowy wpis w tablicy themes[] (src/theme.c).
 *
 * Kolory zalezne od "Koloru okien" z Ustawien nie sa wpisane na stale: punkt
 * gradientu mowi, jak je policzyc z pary akcentu (jasny, ciemny). */

#define THEME_STOPS 5

struct theme_stop {
    int16_t pos;             /* miejsce w gradiencie: 0 = gora, 1000 = dol */
    uint8_t dark;            /* 0 = jasny kolor pary, 100 = ciemny */
    int8_t  tone;            /* ile domieszac bieli (+) albo czerni (-), w procentach */
};

struct theme_grad { struct theme_stop s[THEME_STOPS]; };   /* zawsze THEME_STOPS punktow */
struct theme_pair { uint32_t light, dark; };

struct theme {
    const char *name;

    /* wymiary okna */
    int title_h;             /* pasek tytulu razem z gorna krawedzia */
    int border;              /* boczna i dolna ramka (powiekszone okno jej nie ma) */
    int radius, radius_bottom;
    int shadow_blur, shadow_dy, shadow_active, shadow_idle;   /* cien: rozmycie, opuszczenie, sila 0-255 */
    int btn_w, btn_h, btn_gap, btn_radius;

    /* wymiary paska zadan */
    int taskbar_h, start_w, task_w, task_gap, tray_w;

    /* kolory */
    struct theme_grad title, button, taskbar, tray, push;
    uint32_t idle_tint;      /* nieaktywne okno: akcent zmieszany z tym kolorem... */
    int idle_percent;        /* ...w takim procencie */
    struct theme_pair close, start;
    uint32_t window_bg, title_text, title_text_idle, text_shadow, glyph;
    uint32_t bar_text, bar_text_dim, start_text, start_text_shadow;

    /* przyciski, pola i menu */
    struct theme_pair push_face;
    int push_radius, field_radius;
    uint32_t text, text_dim, text_error, text_ok, text_off;
    uint32_t field_bg, field_border, menu_left, menu_right, line;
};

extern const struct theme *theme;                    /* wybrany motyw */

struct theme_pair theme_accent(int active);          /* kolory okna aktywnego / nieaktywnego */
uint32_t theme_shade(struct theme_pair c, int dark, int tone);
void theme_fill(struct rect r, const int16_t radius[4], const struct theme_grad *g, struct theme_pair c);
/* Szklany przycisk: obwodka + gradient; hot = kursor nad przyciskiem, down = wcisniety */
void theme_button(struct rect r, int radius, struct theme_pair c, int hot, int down);
/* Cien okna - liczony tylko w pasach dookola, nie pod cala powierzchnia */
void theme_shadow(struct rect r, int active);
struct rect theme_shadow_bounds(struct rect r);      /* okno razem z cieniem */
/* Cala ramka okna (cien, belka, boki) bez przyciskow; uzywaja jej tez panele i okienka dialogowe */
void theme_frame(struct rect r, int active);
/* Ramka z napisem na belce i jasnym wnetrzem */
void theme_panel(struct rect r, const char *title);

/* Napisy (UTF-8) ladna czcionka */
void theme_label(int font, int x, int y, int max_w, const char *s, uint32_t color, uint32_t shadow);
void theme_text(int font, int x, int y, const char *s, uint32_t color);
int  theme_text_width(int font, const char *s);
void theme_text_center(int font, struct rect r, const char *s, uint32_t color);
/* Zamienniki gfx_text / gfx_text_width dla okien programow */
static inline void ui_text(int x, int y, const char *s, uint32_t color) { theme_text(FONT_REGULAR, x, y - 1, s, color); }
static inline int ui_text_width(const char *s) { return theme_text_width(FONT_REGULAR, s); }

/* Przyciski i pola w programach */
enum { PUSH_NORMAL, PUSH_MAIN, PUSH_OFF };           /* zwykly, glowny (kolorowy), niedostepny */
void theme_push(struct rect r, const char *text, int kind);
void theme_field(struct rect r, int active);         /* samo pole, bez tekstu */
void theme_input(struct rect r, const char *text, int masked, int active);   /* pole z tekstem albo kropkami */
void theme_check(int x, int y, int on);              /* kwadracik 16x16 z ptaszkiem */
void theme_select(struct rect r, int radius);        /* zaznaczony wiersz listy / menu */
void theme_glass(struct rect r, int radius, uint32_t color, int alpha);      /* przezroczysty prostokat */
void theme_avatar(int x, int y, int d, const char *name);                    /* obrazek konta: inicjal */

void theme_logo(int x, int y, int d);                /* znak NaszOS: "N" w kolorowym krazku */

#endif
