/* Motywy pulpitu - opis w theme.h */

#include "theme.h"
#include "gui.h"
#include "string.h"

static const struct theme themes[] = {
    {
        .name = "Landrynka",
        .title_h = 30, .border = 4, .radius = 9, .radius_bottom = 5,
        .shadow_blur = 10, .shadow_dy = 4, .shadow_active = 120, .shadow_idle = 60,
        .btn_w = 24, .btn_h = 20, .btn_gap = 3, .btn_radius = 6,
        .taskbar_h = 40, .start_w = 108, .task_w = 172, .task_gap = 4, .tray_w = 124,

        /* jasna kreska u gory, "szklana" polowa, potem coraz ciemniej i odblask na dole */
        .title   = { { { 0, 0, 45 }, { 120, 0, 12 }, { 480, 35, 4 }, { 560, 60, 0 }, { 1000, 10, 10 } } },
        .button  = { { { 0, 0, 55 }, { 450, 0, 22 }, { 520, 30, 0 }, { 800, 50, 0 }, { 1000, 0, 20 } } },
        .taskbar = { { { 0, 0, 50 }, { 90, 0, 14 }, { 450, 45, 0 }, { 550, 70, 0 }, { 1000, 100, -25 } } },
        .tray    = { { { 0, 0, 65 }, { 90, 0, 34 }, { 450, 0, 12 }, { 550, 20, 0 }, { 1000, 70, 0 } } },
        .push    = { { { 0, 0, 0 }, { 450, 18, 0 }, { 520, 45, 0 }, { 850, 70, 0 }, { 1000, 25, 0 } } },
        .idle_tint = 0xA3AFC2, .idle_percent = 65,
        .close = { 0xF0564A, 0xB01E2E },
        .start = { 0xFB9A28, 0xD9480F },
        .window_bg = 0xF3F4F6,
        .title_text = 0xFFFFFF, .title_text_idle = 0xEEF2F8, .text_shadow = 0x0B1533, .glyph = 0xFFFFFF,
        .bar_text = 0xFFFFFF, .bar_text_dim = 0xDCE6F8,
        .start_text = 0xFFFFFF, .start_text_shadow = 0x7C2D12,
        .push_face = { 0xFFFFFF, 0xC3D0E6 }, .push_radius = 6, .field_radius = 4,
        .text = 0x14213D, .text_dim = 0x5B6882, .text_error = 0xB91C1C, .text_ok = 0x15803D, .text_off = 0xA3ACBB,
        .field_bg = 0xFFFFFF, .field_border = 0x8593AB, .menu_left = 0xFFFFFF, .menu_right = 0xDFE9F8,
        .line = 0xC5D0E2,
    },
};

const struct theme *theme = &themes[0];

struct theme_pair theme_accent(int active)
{
    struct theme_pair c = { gui_accent_color(), gui_accent_dark() };
    if (!active) {
        c.light = gfx_mix(c.light, theme->idle_tint, theme->idle_percent, 100);
        c.dark = gfx_mix(c.dark, theme->idle_tint, theme->idle_percent, 100);
    }
    return c;
}

uint32_t theme_shade(struct theme_pair c, int dark, int tone)
{
    uint32_t v = gfx_mix(c.light, c.dark, dark, 100);
    return tone < 0 ? gfx_mix(v, 0x000000, -tone, 100) : gfx_mix(v, 0xFFFFFF, tone, 100);
}

static int visible(struct rect r)
{
    return gfx_clip_rect(&r.x, &r.y, &r.w, &r.h);
}

/* Kolor w calym wierszu jest ten sam, wiec wiersze kladziemy hurtem (gfx_fill),
 * a piksel po pikselu liczymy tylko male kwadraciki w zaokraglonych rogach. */
void theme_fill(struct rect r, const int16_t radius[4], const struct theme_grad *g, struct theme_pair c)
{
    struct rect v = r, saved = gfx_get_clip();
    if (!gfx_clip_rect(&v.x, &v.y, &v.w, &v.h))
        return;                              /* nic nie widac - szkoda liczyc kolory */
    uint32_t col[THEME_STOPS];
    for (int i = 0; i < THEME_STOPS; i++)
        col[i] = theme_shade(c, g->s[i].dark, g->s[i].tone);
    int k = 0;
    for (int y = v.y; y < v.y + v.h; y++) {
        int row = y - r.y, pos = r.h > 1 ? row * 1000 / (r.h - 1) : 0;
        while (k < THEME_STOPS - 2 && pos > g->s[k + 1].pos)
            k++;
        uint32_t color = gfx_mix(col[k], col[k + 1], pos - g->s[k].pos, g->s[k + 1].pos - g->s[k].pos);
        int left = 0, right = 0;             /* szerokosc rogow w tym wierszu */
        if (radius) {
            left = row < radius[0] ? radius[0] : row >= r.h - radius[3] ? radius[3] : 0;
            right = row < radius[1] ? radius[1] : row >= r.h - radius[2] ? radius[2] : 0;
        }
        gfx_fill(r.x + left, y, r.w - left - right, 1, color);
        for (int side = 0; side < 2; side++) {
            int w = side ? right : left;
            struct rect q = { side ? r.x + r.w - w : r.x, y, w, 1 };
            if (!w || !gfx_clip_rect(&q.x, &q.y, &q.w, &q.h))
                continue;
            gfx_set_clip(&q);
            gfx_fill_round(r.x, r.y, r.w, r.h, radius, color);
            gfx_set_clip(&saved);
        }
    }
}

void theme_button(struct rect r, int radius, struct theme_pair c, int hot, int down)
{
    if (!visible(r))
        return;
    int16_t out[4], in[4];
    for (int i = 0; i < 4; i++) {
        out[i] = (int16_t)radius;
        in[i] = (int16_t)(radius - 1);
    }
    gfx_fill_round(r.x, r.y, r.w, r.h, out, theme_shade(c, 100, -35));
    if (hot) {
        c.light = gfx_mix(c.light, 0xFFFFFF, 1, 4);
        c.dark = gfx_mix(c.dark, 0xFFFFFF, 1, 5);
    }
    if (down) {
        c.light = gfx_mix(c.light, c.dark, 3, 4);
        c.dark = gfx_mix(c.dark, 0x000000, 1, 5);
    }
    struct rect i = { r.x + 1, r.y + 1, r.w - 2, r.h - 2 };
    theme_fill(i, in, &theme->button, c);
}

struct rect theme_shadow_bounds(struct rect r)
{
    int e = theme->shadow_blur + 1;
    struct rect b = { r.x - e, r.y - e, r.w + 2 * e, r.h + 2 * e + theme->shadow_dy };
    return b;
}

void theme_shadow(struct rect r, int active)
{
    const struct theme *t = theme;
    int16_t top = (int16_t)t->radius, bot = (int16_t)t->radius_bottom;
    int16_t rr[4] = { top, top, bot, bot };
    struct rect b = theme_shadow_bounds(r), saved = gfx_get_clip();
    int y1 = r.y + top, y2 = r.y + r.h - bot;
    struct rect strip[4] = {
        { b.x, b.y, b.w, y1 - b.y },                        /* gora z rogami */
        { b.x, y1, r.x - b.x, y2 - y1 },                    /* lewy bok */
        { r.x + r.w, y1, b.x + b.w - r.x - r.w, y2 - y1 },  /* prawy bok */
        { b.x, y2, b.w, b.y + b.h - y2 },                   /* dol z rogami */
    };
    for (int i = 0; i < 4; i++) {
        struct rect s = strip[i];
        if (!gfx_clip_rect(&s.x, &s.y, &s.w, &s.h))
            continue;
        gfx_set_clip(&s);
        gfx_shadow(r.x, r.y + t->shadow_dy, r.w, r.h, rr, t->shadow_blur, 0x000000,
                   active ? t->shadow_active : t->shadow_idle, r.x, r.y, r.w, r.h, rr);
        gfx_set_clip(&saved);
    }
}

void theme_logo(int x, int y, int d)
{
    static const uint32_t col[3] = { 0x5EEAD4, 0x0D9488, 0x134E7A };
    static const uint8_t a[3] = { 255, 255, 255 };
    static const int16_t pos[3] = { 0, 500, 1000 };
    int16_t ro[4], ri[4];
    int in = d - 4;
    for (int i = 0; i < 4; i++) {
        ro[i] = (int16_t)(d / 2);
        ri[i] = (int16_t)(in / 2);
    }
    gfx_fill_round(x, y, d, d, ro, 0xFFFFFF);
    gfx_fill_grad(x + 2, y + 2, in, in, ri, 1, 160, 0, 3, col, a, pos);
    int h = d * 11 / 24, w = d * 10 / 24, bar = d / 10 > 2 ? d / 10 : 2;   /* litera N */
    int lx = x + (d - w) / 2, ly = y + (d - h) / 2;
    gfx_fill(lx, ly, bar, h, 0xFFFFFF);
    gfx_fill(lx + w - bar, ly, bar, h, 0xFFFFFF);
    for (int k = 0; k < h; k++)
        gfx_fill(lx + k * (w - bar) / (h - 1), ly + k, bar, 1, 0xFFFFFF);
}

/* ---------- ramki ---------- */

static void corners(int16_t out[4], int r)
{
    for (int i = 0; i < 4; i++)
        out[i] = (int16_t)(r > 0 ? r : 0);
}

void theme_frame(struct rect r, int active)
{
    const struct theme *t = theme;
    struct theme_pair c = theme_accent(active);
    int16_t rt = (int16_t)t->radius, rb = (int16_t)t->radius_bottom;
    int16_t top[4] = { rt, rt, 0, 0 }, top_in[4] = { rt - 1, rt - 1, 0, 0 };
    int16_t bot[4] = { 0, 0, rb, rb }, bot_in[4] = { 0, 0, rb - 1, rb - 1 };
    uint32_t edge = theme_shade(c, 100, -35), body = theme_shade(c, 25, 0);
    int b = t->border, y = r.y + t->title_h, bh = r.h - t->title_h;

    theme_shadow(r, active);
    gfx_fill_round(r.x, r.y, r.w, t->title_h, top, edge);
    struct rect bar = { r.x + 1, r.y + 1, r.w - 2, t->title_h - 1 };
    theme_fill(bar, top_in, &t->title, c);

    int foot = b > rb ? b : rb;                             /* dolny pas z rogami */
    gfx_fill_round(r.x, r.y + r.h - foot, r.w, foot, bot, edge);
    gfx_fill_round(r.x + 1, r.y + r.h - foot, r.w - 2, foot - 1, bot_in, body);
    gfx_fill(r.x, y, 1, bh - foot, edge);                   /* boki */
    gfx_fill(r.x + 1, y, b - 1, bh - foot, body);
    gfx_fill(r.x + r.w - b, y, b - 1, bh - foot, body);
    gfx_fill(r.x + r.w - 1, y, 1, bh - foot, edge);
}

void theme_panel(struct rect r, const char *title)
{
    const struct theme *t = theme;
    theme_frame(r, 1);
    gfx_fill(r.x + t->border, r.y + t->title_h, r.w - 2 * t->border, r.h - t->title_h - t->border, t->window_bg);
    theme_label(FONT_BOLD, r.x + t->border + 8, r.y + (t->title_h - font_height(FONT_BOLD)) / 2 + 1, r.w - 30,
                title, t->title_text, t->text_shadow);
}

/* ---------- napisy ---------- */

/* Czy napis moze byc widac (szerokosc z zapasem) - inaczej nie ruszamy czcionki */
static int text_visible(int font, int x, int y, size_t n)
{
    int h = font_height(font);
    struct rect r = { x - 2, y, (int)n * h * 3 / 2 + 8, h + 1 };
    return visible(r);
}

/* Tekst UTF-8 z cieniem; za dlugi konczy sie wielokropkiem */
void theme_label(int font, int x, int y, int max_w, const char *s, uint32_t color, uint32_t shadow)
{
    char buf[64];
    unsigned n = (unsigned)strlen(s);
    if (!text_visible(font, x, y, n))
        return;
    if (font_width(font, s, n) > max_w) {
        n = font_fit(font, s, n, max_w - font_width(font, "...", 3));
        if (n > sizeof(buf) - 4)
            n = sizeof(buf) - 4;
        memcpy(buf, s, n);
        memcpy(buf + n, "...", 3);
        n += 3;
        s = buf;
    }
    font_draw(font, x + 1, y + 1, s, n, shadow);
    font_draw(font, x, y, s, n, color);
}

void theme_text(int font, int x, int y, const char *s, uint32_t color)
{
    unsigned n = (unsigned)strlen(s);
    if (text_visible(font, x, y, n))
        font_draw(font, x, y, s, n, color);
}

int theme_text_width(int font, const char *s)
{
    return font_width(font, s, (unsigned)strlen(s));
}

void theme_text_center(int font, struct rect r, const char *s, uint32_t color)
{
    theme_text(font, r.x + (r.w - theme_text_width(font, s)) / 2, r.y + (r.h - font_height(font)) / 2, s, color);
}

/* ---------- przyciski i pola ---------- */

void theme_push(struct rect r, const char *text, int kind)
{
    const struct theme *t = theme;
    if (!visible(r))
        return;
    if (kind == PUSH_MAIN) {
        theme_button(r, t->push_radius, t->start, 0, 0);
        theme_label(FONT_BOLD, r.x + (r.w - theme_text_width(FONT_BOLD, text)) / 2,
                    r.y + (r.h - font_height(FONT_BOLD)) / 2, r.w, text, t->start_text, t->start_text_shadow);
        return;
    }
    int16_t out[4], in[4];
    corners(out, t->push_radius);
    corners(in, t->push_radius - 1);
    uint32_t edge = gfx_mix(gui_accent_dark(), t->field_border, kind == PUSH_OFF ? 9 : 4, 10);
    gfx_fill_round(r.x, r.y, r.w, r.h, out, edge);
    struct rect i = { r.x + 1, r.y + 1, r.w - 2, r.h - 2 };
    theme_fill(i, in, &t->push, t->push_face);
    theme_text_center(FONT_REGULAR, r, text, kind == PUSH_OFF ? t->text_off : t->text);
}

void theme_field(struct rect r, int active)
{
    const struct theme *t = theme;
    int16_t out[4], in[4];
    int b = active ? 2 : 1;
    corners(out, t->field_radius);
    corners(in, t->field_radius - b);
    gfx_fill_round(r.x, r.y, r.w, r.h, out, active ? gui_accent_color() : t->field_border);
    gfx_fill_round(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, in, t->field_bg);
}

void theme_input(struct rect r, const char *text, int masked, int active)
{
    const struct theme *t = theme;
    theme_field(r, active);
    int x = r.x + 9;
    if (masked) {
        static const int16_t dot[4] = { 4, 4, 4, 4 };
        for (size_t i = 0; i < strlen(text); i++, x += 12)
            if (x < r.x + r.w - 14)
                gfx_fill_round(x, r.y + (r.h - 8) / 2, 8, 8, dot, t->text);
        if (x > r.x + r.w - 12)
            x = r.x + r.w - 12;
    } else {
        theme_text(FONT_REGULAR, x, r.y + (r.h - font_height(FONT_REGULAR)) / 2, text, t->text);
        x += theme_text_width(FONT_REGULAR, text);
    }
    if (active)
        gfx_fill(x + 1, r.y + 6, 2, r.h - 12, t->text);     /* kursor tekstu */
}

void theme_check(int x, int y, int on)
{
    struct rect r = { x, y, 16, 16 };
    theme_field(r, 0);
    if (!on)
        return;
    uint32_t c = gui_accent_dark();
    for (int i = 0; i < 3; i++)
        gfx_fill(x + 3 + i, y + 7 + i, 2, 3, c);
    for (int i = 0; i < 6; i++)
        gfx_fill(x + 6 + i, y + 9 - i, 2, 3, c);
}

void theme_select(struct rect r, int radius)
{
    int16_t rr[4];
    corners(rr, radius);
    theme_fill(r, rr, &theme->title, theme_accent(1));
}

void theme_glass(struct rect r, int radius, uint32_t color, int alpha)
{
    int16_t rr[4];
    corners(rr, radius);
    gfx_tint_round(r.x, r.y, r.w, r.h, rr, color, alpha);
}

void theme_avatar(int x, int y, int d, const char *name)
{
    static const struct theme_pair colors[6] = {
        { 0x60A5FA, 0x1D4ED8 }, { 0x4ADE80, 0x15803D }, { 0xFB7185, 0xBE123C },
        { 0xC084FC, 0x7E22CE }, { 0xFDBA74, 0xC2410C }, { 0x2DD4BF, 0x0F766E },
    };
    unsigned h = 0;
    for (const char *p = name; *p; p++)
        h = h * 31 + (unsigned char)*p;
    int16_t out[4], in[4];
    int b = d >= 40 ? 3 : 1;
    corners(out, d / 4);
    corners(in, d / 4 - b);
    gfx_fill_round(x, y, d, d, out, 0xFFFFFF);
    struct rect i = { x + b, y + b, d - 2 * b, d - 2 * b };
    theme_fill(i, in, &theme->button, colors[h % 6]);
    char s[2] = { name[0] >= 'a' && name[0] <= 'z' ? (char)(name[0] - 32) : name[0], 0 };
    int f = font_pick(d * 6 / 10, 1, 0, FAM_SANS);
    theme_label(f, x + (d - theme_text_width(f, s)) / 2, y + (d - font_height(f)) / 2, d, s, 0xFFFFFF,
                theme_shade(colors[h % 6], 100, -30));
}
