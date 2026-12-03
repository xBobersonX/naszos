/* Pulpit: tlo z ikonami, okna, pasek zadan z menu Start i zegarem.
 *
 * Rysowanie: kazda zmiana zglasza prostokat do odswiezenia (invalidate).
 * Raz na obrot petli skladamy tylko ten fragment: tlo -> ikony -> okna od
 * najnizszego do najwyzszego -> pasek zadan -> menu, a potem kopiujemy go
 * na ekran. Okna sa trzymane w tablicy order[] - ostatnie jest na wierzchu
 * i ma "fokus" (dostaje klawisze). Zminimalizowane okna nie sa rysowane,
 * widac je tylko na pasku zadan. */

#include "gui.h"
#include "gfx.h"
#include "vga.h"
#include "mouse.h"
#include "keyboard.h"
#include "timer.h"
#include "rtc.h"
#include "string.h"
#include "power.h"
#include "shell.h"
#include "thread.h"
#include "kernel.h"
#include "login.h"
#include "users.h"
#include "theme.h"
#include "font.h"

#define TASKBAR_H   (theme->taskbar_h)
#define TITLE_H     (theme->title_h)
#define MAX_WINDOWS 8
#define DOUBLE_CLICK_TICKS 45    /* 450 ms */

static int W, H;
static struct window windows[MAX_WINDOWS];
static struct window *order[MAX_WINDOWS];
static int count;

static struct rect dirty;
static int quit;
static int logout;                   /* wybrano "Wyloguj" - wracamy do ekranu logowania */
static int menu_open, menu_hover = -1;
static int selected_icon = -1;

/* Przycisk pod kursorem (podswietlony) */
enum { HOT_NONE, HOT_MINIMIZE, HOT_MAXIMIZE, HOT_CLOSE, HOT_TASK, HOT_START };
static int hot;
static struct window *hot_win;

static struct window *dragging;
static struct window *capture;      /* okno, ktoremu przekazujemy przeciaganie (app->drag) */
static int drag_dx, drag_dy;

/* Zmiana rozmiaru: ktore krawedzie ciagniemy, i stan z chwili chwycenia */
enum { EDGE_LEFT = 1, EDGE_RIGHT = 2, EDGE_TOP = 4, EDGE_BOTTOM = 8 };
#define GRIP 6                   /* szerokosc pasa przy krawedzi, za ktory mozna chwycic */
static struct window *resizing;
static int resize_edges, resize_mx, resize_my;
static struct rect resize_start;

/* Powiekszone okno "odkleja sie" dopiero, gdy mysz ruszy sie z wcisnietym przyciskiem */
static struct window *unsnap;
static int unsnap_x, unsnap_y;

static uint32_t last_click_tick;
static int last_click_x, last_click_y;

/* ---------- pomocnicze ---------- */

static void invalidate(struct rect r)
{
    dirty = rect_union(dirty, r);
}

static void invalidate_all(void)
{
    struct rect r = { 0, 0, W, H };
    invalidate(r);
}

static void invalidate_window(struct window *w)
{
    invalidate(w->maximized ? w->r : theme_shadow_bounds(w->r));
}

static void invalidate_taskbar(void)
{
    struct rect bar = { 0, H - TASKBAR_H, W, TASKBAR_H };
    invalidate(bar);
}

static struct rect intersect(struct rect a, struct rect b)
{
    int x0 = a.x > b.x ? a.x : b.x, y0 = a.y > b.y ? a.y : b.y;
    int x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    struct rect r = { x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0 };
    return r;
}

/* Grubosc ramki - powiekszone okno siega do krawedzi ekranu i jej nie ma */
static int border(const struct window *w)
{
    return w->maximized ? 0 : theme->border;
}

static struct rect client_rect(const struct window *w)
{
    int b = border(w);
    struct rect r = { w->r.x + b, w->r.y + TITLE_H, w->r.w - 2 * b, w->r.h - TITLE_H - b };
    return r;
}

/* n-ty przycisk od prawej na pasku tytulu: 0 = zamknij, 1 = powieksz, 2 = pomniejsz */
static struct rect title_button(const struct window *w, int n)
{
    const struct theme *t = theme;
    struct rect r = { w->r.x + w->r.w - t->border - 2 - (n + 1) * t->btn_w - n * t->btn_gap,
                      w->r.y + (t->title_h - t->btn_h) / 2 + 1, t->btn_w, t->btn_h };
    return r;
}

static struct rect close_rect(const struct window *w)    { return title_button(w, 0); }
static struct rect maximize_rect(const struct window *w) { return title_button(w, 1); }
static struct rect minimize_rect(const struct window *w) { return title_button(w, 2); }

struct rect gui_client_screen(const struct window *w)
{
    return client_rect(w);
}

struct rect gui_client_size(const struct window *w)
{
    struct rect c = client_rect(w);
    c.x = c.y = 0;
    return c;
}

/* Okno z fokusem = najwyzsze niezminimalizowane */
static struct window *focused(void)
{
    for (int i = count - 1; i >= 0; i--)
        if (!order[i]->minimized)
            return order[i];
    return 0;
}

int gui_is_focused(const struct window *w)
{
    return focused() == w;
}

/* ---------- okna ---------- */

struct window *gui_open(const struct app *app, const char *title, int w, int h, void *state)
{
    int slot = -1;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (!windows[i].used) {
            slot = i;
            break;
        }
    if (slot < 0)
        return 0;

    struct window *win = &windows[slot];
    memset(win, 0, sizeof(*win));
    win->used = 1;
    win->app = app;
    win->state = state;
    win->r.w = w + 2 * theme->border;
    win->r.h = h + TITLE_H + theme->border;
    win->r.x = 150 + count * 36;           /* kolejne okna "kaskada" */
    win->r.y = 40 + count * 36;
    if (win->r.x + win->r.w > W)
        win->r.x = W - win->r.w > 0 ? W - win->r.w : 0;
    if (win->r.y + win->r.h > H - TASKBAR_H)
        win->r.y = H - TASKBAR_H - win->r.h > 0 ? H - TASKBAR_H - win->r.h : 0;
    gui_set_title(win, title);

    struct window *prev = focused();
    order[count++] = win;
    if (prev)
        invalidate_window(prev);           /* traci fokus - inny kolor paska */
    invalidate_window(win);
    return win;
}

void gui_close(struct window *w)
{
    if (!w || !w->used)
        return;
    if (w->app->destroy)
        w->app->destroy(w);
    int i = 0;
    while (i < count && order[i] != w)
        i++;
    for (; i < count - 1; i++)
        order[i] = order[i + 1];
    count--;
    if (dragging == w)
        dragging = 0;
    if (capture == w)
        capture = 0;
    if (resizing == w)
        resizing = 0;
    if (unsnap == w)
        unsnap = 0;
    if (hot_win == w) {
        hot = HOT_NONE;
        hot_win = 0;
    }
    if (!w->minimized)
        invalidate_window(w);
    w->used = 0;
    if (focused())
        invalidate_window(focused());
    invalidate_taskbar();
}

void gui_redraw(struct window *w)
{
    if (!w->minimized)
        invalidate(client_rect(w));
}

void gui_set_title(struct window *w, const char *title)
{
    size_t n = 0;
    while (title[n] && n < sizeof(w->title) - 1) {
        w->title[n] = title[n];
        n++;
    }
    w->title[n] = '\0';
    if (!w->minimized)
        invalidate_window(w);
    invalidate_taskbar();
}

static void move_in_order(struct window *w, int to_top)
{
    int i = 0;
    while (order[i] != w)
        i++;
    if (to_top) {
        for (; i < count - 1; i++)
            order[i] = order[i + 1];
        order[count - 1] = w;
    } else {
        for (; i > 0; i--)
            order[i] = order[i - 1];
        order[0] = w;
    }
}

static void focus(struct window *w)
{
    struct window *prev = focused();
    if (prev == w && !w->minimized)
        return;
    w->minimized = 0;
    move_in_order(w, 1);
    invalidate_window(w);
    if (prev)
        invalidate_window(prev);
    invalidate_taskbar();
}

static void minimize(struct window *w)
{
    if (w->minimized)
        return;
    invalidate_window(w);
    w->minimized = 1;
    move_in_order(w, 0);                   /* na spod - fokus dostaje nastepne okno */
    if (dragging == w)
        dragging = 0;
    if (capture == w)
        capture = 0;
    if (focused())
        invalidate_window(focused());
    invalidate_taskbar();
}

/* Powiekszenie na caly pulpit (nad paskiem zadan) albo powrot do poprzedniego miejsca */
static void toggle_maximize(struct window *w)
{
    invalidate_window(w);
    if (w->maximized) {
        w->r = w->normal;
        w->maximized = 0;
    } else {
        w->normal = w->r;
        w->r.x = 0;
        w->r.y = 0;
        w->r.w = W;
        w->r.h = H - TASKBAR_H;
        w->maximized = 1;
    }
    if (dragging == w)
        dragging = 0;
    if (capture == w)
        capture = 0;
    if (w->app->resize)
        w->app->resize(w);
    invalidate_window(w);
}

void gui_maximize(struct window *w)
{
    if (!w->maximized)
        toggle_maximize(w);
}

/* Program chce inny rozmiar okna (np. plotno graficzne) */
void gui_set_client_size(struct window *w, int cw, int ch)
{
    if (w->maximized)
        return;                          /* powiekszone zostaje powiekszone - tresc stanie na srodku */
    invalidate_window(w);
    w->r.w = cw + 2 * theme->border;
    w->r.h = ch + TITLE_H + theme->border;
    if (w->r.x + w->r.w > W)
        w->r.x = W - w->r.w > 0 ? W - w->r.w : 0;
    if (w->r.y + w->r.h > H - TASKBAR_H)
        w->r.y = H - TASKBAR_H - w->r.h > 0 ? H - TASKBAR_H - w->r.h : 0;
    invalidate_window(w);
}

static void draw_title_buttons(struct window *w, struct theme_pair c, int active)
{
    uint32_t g = theme->glyph;
    int rad = theme->btn_radius;

    struct rect m = minimize_rect(w);                       /* pomniejsz: kreska */
    theme_button(m, rad, c, hot == HOT_MINIMIZE && hot_win == w, 0);
    gfx_fill(m.x + 7, m.y + m.h - 7, m.w - 14, 2, g);

    struct rect x = maximize_rect(w);                       /* powieksz: kwadrat, przywroc: dwa */
    theme_button(x, rad, c, hot == HOT_MAXIMIZE && hot_win == w, 0);
    int gx = x.x + (x.w - 10) / 2, gy = x.y + (x.h - 10) / 2;
    if (w->maximized) {
        gfx_fill(gx + 3, gy, 8, 2, g);                      /* tylny kwadrat: tylko to, co wystaje */
        gfx_fill(gx + 10, gy, 1, 7, g);
        gfx_fill(gx + 8, gy + 6, 3, 1, g);
        gfx_frame(gx - 1, gy + 3, 8, 8, g);
        gfx_fill(gx - 1, gy + 3, 8, 2, g);
    } else {
        gfx_frame(gx, gy, 10, 10, g);
        gfx_fill(gx, gy, 10, 2, g);
    }

    struct rect k = close_rect(w);                          /* zamknij: krzyzyk */
    struct theme_pair cc = theme->close;
    if (!active) {
        cc.light = gfx_mix(cc.light, theme->idle_tint, 1, 2);
        cc.dark = gfx_mix(cc.dark, theme->idle_tint, 1, 2);
    }
    theme_button(k, rad, cc, hot == HOT_CLOSE && hot_win == w, 0);
    int kx = k.x + (k.w - 10) / 2, ky = k.y + (k.h - 9) / 2;
    for (int i = 0; i < 9; i++) {
        gfx_fill(kx + i, ky + i, 2, 1, g);
        gfx_fill(kx + 8 - i, ky + i, 2, 1, g);
    }
}

static void draw_frame(struct window *w, int active)
{
    const struct theme *t = theme;
    struct theme_pair c = theme_accent(active);
    struct rect r = w->r, client = client_rect(w);

    if (w->maximized) {
        struct rect bar = { r.x, r.y, r.w, t->title_h };
        theme_fill(bar, 0, &t->title, c);
    } else {
        theme_frame(r, active);
    }
    draw_title_buttons(w, c, active);
    int tx = r.x + t->border + 4;
    if (w->app->icon) {
        icon_draw(w->app->icon, tx, r.y + (t->title_h - 16) / 2, 16);
        tx += 22;
    }
    theme_label(FONT_BOLD, tx, r.y + (t->title_h - font_height(FONT_BOLD)) / 2 + 1, minimize_rect(w).x - 8 - tx,
          w->title, active ? t->title_text : t->title_text_idle,
          active ? t->text_shadow : theme_shade(c, 100, -20));
    gfx_fill(client.x, client.y, client.w, client.h, t->window_bg);
}

static void draw_window(struct window *w, int active)
{
    struct rect r = w->maximized ? w->r : theme_shadow_bounds(w->r);
    struct rect saved = gfx_get_clip(), client = client_rect(w);
    if (!gfx_clip_rect(&r.x, &r.y, &r.w, &r.h))
        return;                                             /* odswiezany kawalek omija to okno */
    draw_frame(w, active);
    if (w->app->draw) {
        struct rect inner = intersect(saved, client);
        if (inner.w > 0 && inner.h > 0) {
            gfx_set_clip(&inner);                           /* program nie wyjdzie poza okno */
            w->app->draw(w, client);
            gfx_set_clip(&saved);
        }
    }
}

/* ---------- ikony pulpitu ---------- */

static void open_terminal(void) { app_open_terminal("Terminal", shell_terminal, 0); }

struct entry { int icon; const char *name; void (*open)(void); };
static const struct entry desk[] = {
    { ICON_TERMINAL, "Terminal",     open_terminal },
    { ICON_BROWSER,  "Przeglądarka", app_open_browser },
    { ICON_FILES,    "Pliki",        app_open_files },
    { ICON_SNAKE,    "Snake",        app_open_snake },
    { ICON_PIANO,    "Pianino",      app_open_piano },
    { ICON_CALENDAR, "Kalendarz",    app_open_calendar },
    { ICON_SETTINGS, "Ustawienia",   app_open_settings },
    { ICON_ABOUT,    "O systemie",   app_open_about },
};
#define DESK_COUNT ((int)(sizeof(desk) / sizeof(desk[0])))

static struct rect icon_rect(int i)
{
    int rows = (H - TASKBAR_H - 16) / 100;          /* nie mieszcza sie - druga kolumna */
    if (rows < 1)
        rows = 1;
    struct rect r = { 16 + (i / rows) * 104, 16 + (i % rows) * 100, 96, 92 };
    return r;
}

static void draw_icons(void)
{
    for (int i = 0; i < DESK_COUNT; i++) {
        struct rect r = icon_rect(i), seen = { r.x - 6, r.y, r.w + 12, r.h };
        if (!gfx_clip_rect(&seen.x, &seen.y, &seen.w, &seen.h))
            continue;
        if (i == selected_icon) {
            theme_glass(r, 10, gui_accent_color(), 120);
            struct rect in = { r.x + 1, r.y + 1, r.w - 2, r.h - 2 };
            theme_glass(in, 9, 0xFFFFFF, 40);
        }
        icon_draw(desk[i].icon, r.x + (r.w - 48) / 2, r.y + 10, 48);
        theme_label(FONT_REGULAR, r.x + (r.w - theme_text_width(FONT_REGULAR, desk[i].name)) / 2, r.y + 65, r.w + 12,
                    desk[i].name, 0xFFFFFF, 0x0B1020);
    }
}

/* ---------- pasek zadan i menu Start ---------- */

static struct rect start_rect(void)
{
    struct rect r = { 4, H - TASKBAR_H + 4, theme->start_w, TASKBAR_H - 8 };
    return r;
}

static struct rect tray_rect(void)
{
    struct rect r = { W - theme->tray_w, H - TASKBAR_H, theme->tray_w, TASKBAR_H };
    return r;
}

/* n-ty przycisk okna na pasku (kolejnosc jak w tablicy windows[]).
 * Gdy okien jest duzo, przyciski robia sie wezsze, zeby zmiescic sie przed zegarem. */
static struct rect task_button(int n)
{
    int x0 = start_rect().x + theme->start_w + 10;
    int step = theme->task_w + theme->task_gap;
    int room = tray_rect().x - 6 - x0;
    if (count && step * count > room)
        step = room / count;
    struct rect r = { x0 + n * step, H - TASKBAR_H + 5, step - theme->task_gap, TASKBAR_H - 9 };
    return r;
}

static struct rect task_button_of(const struct window *w)
{
    int n = 0;
    for (const struct window *p = windows; p < w; p++)
        n += p->used;
    return task_button(n);
}

static struct window *task_at(int x, int y)
{
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (!windows[i].used)
            continue;
        struct rect b = task_button_of(&windows[i]);
        if (rect_contains(&b, x, y))
            return &windows[i];
    }
    return 0;
}

static void draw_taskbar(void)
{
    const struct theme *t = theme;
    struct rect bar = { 0, H - TASKBAR_H, W, TASKBAR_H }, seen = bar;
    if (!gfx_clip_rect(&seen.x, &seen.y, &seen.w, &seen.h))
        return;
    struct theme_pair c = theme_accent(1);
    struct rect tray = tray_rect();
    bar.w -= tray.w;
    theme_fill(bar, 0, &t->taskbar, c);

    struct rect s = start_rect();
    theme_button(s, s.h / 2, t->start, hot == HOT_START, menu_open);
    theme_logo(s.x + 6, s.y + (s.h - 24) / 2, 24);
    theme_label(FONT_H2, s.x + 37, s.y + (s.h - font_height(FONT_H2)) / 2, s.w - 40, "Start",
          t->start_text, t->start_text_shadow);

    for (int i = 0; i < MAX_WINDOWS; i++) {
        struct window *w = &windows[i];
        if (!w->used)
            continue;
        struct rect b = task_button_of(w);
        int active = focused() == w, over = hot == HOT_TASK && hot_win == w;
        struct theme_pair bc = c;
        if (w->minimized) {                                 /* schowane okno: przygaszony przycisk */
            bc.light = gfx_mix(c.dark, 0x000000, 1, 10);
            bc.dark = gfx_mix(c.dark, 0x000000, 1, 3);
        }
        theme_button(b, 5, bc, over, active);
        int fh = font_height(FONT_REGULAR);
        int tx = 8;
        if (w->app->icon && b.w > 60) {
            icon_draw(w->app->icon, b.x + tx, b.y + (b.h - 16) / 2 + active, 16);
            tx += 21;
        }
        theme_label(FONT_REGULAR, b.x + tx, b.y + (b.h - fh) / 2 + active, b.w - 10 - tx, w->title,
              w->minimized ? t->bar_text_dim : t->bar_text, t->text_shadow);
    }

    theme_fill(tray, 0, &t->tray, c);
    gfx_fill(tray.x, tray.y, 1, tray.h, theme_shade(c, 100, -30));
    gfx_fill(tray.x + 1, tray.y, 1, tray.h, theme_shade(c, 0, 50));
    struct rtc_time now;
    rtc_read(&now);
    char time[16], date[24];
    if (gui_get_settings()->seconds)
        ksnprintf(time, sizeof(time), "%02u:%02u:%02u", now.hour, now.minute, now.second);
    else
        ksnprintf(time, sizeof(time), "%02u:%02u", now.hour, now.minute);
    ksnprintf(date, sizeof(date), "%s %02u.%02u.%u", rtc_day_short[now.weekday], now.day, now.month, now.year);
    theme_label(FONT_BOLD, tray.x + (tray.w - font_width(FONT_BOLD, time, (unsigned)strlen(time))) / 2, tray.y + 4,
          tray.w, time, t->bar_text, t->text_shadow);
    theme_label(FONT_SMALL, tray.x + (tray.w - font_width(FONT_SMALL, date, (unsigned)strlen(date))) / 2, tray.y + 21,
          tray.w, date, t->bar_text, t->text_shadow);
}

/* Menu Start: naglowek z kontem, po lewej programy, po prawej system, na dole wyjscie */
enum { ACT_LOGOUT = 1, ACT_TEXT_MODE, ACT_REBOOT, ACT_SHUTDOWN };
static const struct menu_item { int icon; const char *name; void (*open)(void); int action; } menu[] = {
    { ICON_BROWSER,   "Przeglądarka",  app_open_browser, 0 },        /* lewa kolumna */
    { ICON_FILES,     "Pliki",         app_open_files, 0 },
    { ICON_TERMINAL,  "Terminal",      open_terminal, 0 },
    { ICON_CALENDAR,  "Kalendarz",     app_open_calendar, 0 },
    { ICON_SNAKE,     "Snake",         app_open_snake, 0 },
    { ICON_PIANO,     "Pianino",       app_open_piano, 0 },
    { ICON_SETTINGS,  "Ustawienia",    app_open_settings, 0 },       /* prawa kolumna */
    { ICON_ACCOUNTS,  "Konta",         app_open_accounts, 0 },
    { ICON_ABOUT,     "O systemie",    app_open_about, 0 },
    { ICON_TEXT_MODE, "Tryb tekstowy", 0, ACT_TEXT_MODE },
    { ICON_LOGOUT,    "Wyloguj",       0, ACT_LOGOUT },              /* dolny pas */
    { ICON_REBOOT,    "Restart",       0, ACT_REBOOT },
    { ICON_SHUTDOWN,  "Wyłącz",        0, ACT_SHUTDOWN },
};
#define MENU_LEFT     6
#define MENU_RIGHT    4
#define MENU_COUNT    ((int)(sizeof(menu) / sizeof(menu[0])))
#define MENU_W        430
#define MENU_LEFT_W   236
#define MENU_HEADER_H 68
#define MENU_FOOTER_H 48
#define MENU_ITEM_H   42

static struct rect menu_rect(void)
{
    int h = MENU_HEADER_H + MENU_LEFT * MENU_ITEM_H + 12 + MENU_FOOTER_H;
    struct rect r = { 4, H - TASKBAR_H - h - 3, MENU_W, h };
    return r;
}

static struct rect menu_item_rect(int i)
{
    struct rect m = menu_rect();
    int y = m.y + MENU_HEADER_H + 6;
    if (i < MENU_LEFT) {
        struct rect r = { m.x + 7, y + i * MENU_ITEM_H, MENU_LEFT_W - 13, MENU_ITEM_H - 2 };
        return r;
    }
    i -= MENU_LEFT;
    if (i < MENU_RIGHT) {
        struct rect r = { m.x + MENU_LEFT_W + 6, y + i * MENU_ITEM_H, MENU_W - MENU_LEFT_W - 13, MENU_ITEM_H - 2 };
        return r;
    }
    i -= MENU_RIGHT;
    int w = (MENU_W - 32) / 3;
    struct rect r = { m.x + 8 + i * (w + 8), m.y + m.h - MENU_FOOTER_H + 8, w, MENU_FOOTER_H - 16 };
    return r;
}

static int menu_item_at(int x, int y)
{
    for (int i = 0; i < MENU_COUNT; i++) {
        struct rect r = menu_item_rect(i);
        if (rect_contains(&r, x, y))
            return i;
    }
    return -1;
}

static void draw_menu(void)
{
    const struct theme *t = theme;
    struct rect m = menu_rect(), seen = theme_shadow_bounds(m);
    if (!gfx_clip_rect(&seen.x, &seen.y, &seen.w, &seen.h))
        return;
    struct theme_pair c = theme_accent(1);
    int16_t rt = (int16_t)t->radius, rb = (int16_t)t->radius_bottom;
    int16_t all[4] = { rt, rt, rb, rb }, top[4] = { rt - 1, rt - 1, 0, 0 }, bot[4] = { 0, 0, rb - 1, rb - 1 };
    theme_shadow(m, 1);
    gfx_fill_round(m.x, m.y, m.w, m.h, all, theme_shade(c, 100, -35));

    struct rect head = { m.x + 1, m.y + 1, m.w - 2, MENU_HEADER_H - 1 };
    theme_fill(head, top, &t->title, c);
    const char *name = user_current()[0] ? user_current() : "konsola";
    theme_avatar(m.x + 12, m.y + 10, 48, name);
    int f = font_pick(22, 1, 0, FAM_SANS);
    theme_label(f, m.x + 74, m.y + 10, m.w - 130, name, t->title_text, t->text_shadow);
    theme_label(FONT_SMALL, m.x + 75, m.y + 40, 200, user_is_admin() ? "administrator" : "użytkownik",
                t->title_text, t->text_shadow);
    theme_logo(m.x + m.w - 48, m.y + 16, 36);

    int by = m.y + MENU_HEADER_H, bh = m.h - MENU_HEADER_H - MENU_FOOTER_H;
    gfx_fill(m.x + 1, by, MENU_LEFT_W - 1, bh, t->menu_left);
    gfx_fill(m.x + MENU_LEFT_W, by, 1, bh, t->line);
    gfx_fill(m.x + MENU_LEFT_W + 1, by, m.w - MENU_LEFT_W - 2, bh, t->menu_right);
    gfx_fill(m.x + 1, by, m.w - 2, 2, t->start.light);              /* kolorowa kreska pod naglowkiem */
    struct rect foot = { m.x + 1, by + bh, m.w - 2, MENU_FOOTER_H - 1 };
    theme_fill(foot, bot, &t->taskbar, c);

    for (int i = 0; i < MENU_COUNT; i++) {
        struct rect r = menu_item_rect(i);
        int hover = i == menu_hover, size = i < MENU_LEFT ? 32 : 24;
        if (i >= MENU_LEFT + MENU_RIGHT)
            theme_button(r, t->push_radius, c, hover, 0);
        else if (hover)
            theme_select(r, t->push_radius);
        icon_draw(menu[i].icon, r.x + 6, r.y + (r.h - size) / 2, size);
        int font = i < MENU_LEFT ? FONT_BOLD : FONT_REGULAR;
        int tx = r.x + size + 14, ty = r.y + (r.h - font_height(font)) / 2;
        if (hover || i >= MENU_LEFT + MENU_RIGHT)
            theme_label(font, tx, ty, r.w - size - 16, menu[i].name, t->title_text, t->text_shadow);
        else
            theme_text(font, tx, ty, menu[i].name, t->text);
    }
}

static void set_menu(int open)
{
    menu_open = open;
    menu_hover = -1;
    invalidate(theme_shadow_bounds(menu_rect()));
    invalidate(start_rect());
}

/* ---------- akcje ---------- */

static void menu_action(int i)
{
    if (menu[i].open)
        menu[i].open();
    switch (menu[i].action) {
    case ACT_LOGOUT:    logout = 1; break;
    case ACT_TEXT_MODE: quit = 1; break;
    case ACT_REBOOT:    gfx_end(); system_reboot();
    case ACT_SHUTDOWN:  gfx_end(); system_shutdown();
    }
}

/* ---------- obsluga myszy i klawiatury ---------- */

static void select_icon(int i)
{
    if (i == selected_icon)
        return;
    if (selected_icon >= 0)
        invalidate(icon_rect(selected_icon));
    if (i >= 0)
        invalidate(icon_rect(i));
    selected_icon = i;
}

static int edges_at(const struct window *w, int x, int y)
{
    if (w->maximized)
        return 0;
    int e = 0;
    if (x < w->r.x + GRIP)
        e |= EDGE_LEFT;
    if (x >= w->r.x + w->r.w - GRIP)
        e |= EDGE_RIGHT;
    if (y < w->r.y + 3)                     /* u gory waski pas - nizej jest pasek tytulu */
        e |= EDGE_TOP;
    if (y >= w->r.y + w->r.h - GRIP)
        e |= EDGE_BOTTOM;
    return e;
}

static void do_resize(int x, int y)
{
    const struct app *a = resizing->app;
    int min_w = (a->min_w ? a->min_w : 220) + 2 * theme->border;
    int min_h = (a->min_h ? a->min_h : 100) + TITLE_H + theme->border;
    if (min_w < 160)
        min_w = 160;
    int dx = x - resize_mx, dy = y - resize_my;
    struct rect s0 = resize_start, r = resize_start;

    if (resize_edges & EDGE_RIGHT)
        r.w = s0.w + dx;
    if (resize_edges & EDGE_LEFT)
        r.w = s0.w - dx;
    if (resize_edges & EDGE_BOTTOM)
        r.h = s0.h + dy;
    if (resize_edges & EDGE_TOP)
        r.h = s0.h - dy;
    if (r.w < min_w) r.w = min_w;
    if (r.h < min_h) r.h = min_h;
    if (r.w > W) r.w = W;
    if (r.h > H - TASKBAR_H) r.h = H - TASKBAR_H;
    if (resize_edges & EDGE_LEFT)           /* ciagniemy lewa krawedz - prawa stoi w miejscu */
        r.x = s0.x + s0.w - r.w;
    if (resize_edges & EDGE_TOP) {
        r.y = s0.y + s0.h - r.h;
        if (r.y < 0) {
            r.h += r.y;
            r.y = 0;
        }
    }
    if (r.x != resizing->r.x || r.y != resizing->r.y || r.w != resizing->r.w || r.h != resizing->r.h) {
        invalidate_window(resizing);
        resizing->r = r;
        invalidate_window(resizing);
    }
}

static void end_resize(void)
{
    if (resizing && resizing->app->resize)
        resizing->app->resize(resizing);    /* np. terminal przelicza liczbe wierszy */
    resizing = 0;
}

/* Jak w Windows: przeciagniecie powiekszonego okna przywraca je i od razu przesuwa */
static void do_unsnap(int x, int y)
{
    struct window *w = unsnap;
    int dx = x - unsnap_x, dy = y - unsnap_y;
    if (dx * dx + dy * dy < 36)
        return;
    int rel = W ? (x * 1000 / W) : 0;       /* gdzie w poziomie chwycilismy pasek tytulu */
    toggle_maximize(w);
    invalidate_window(w);
    w->r.x = x - w->r.w * rel / 1000;
    w->r.y = 0;
    invalidate_window(w);
    unsnap = 0;
    dragging = w;
    drag_dx = x - w->r.x;
    drag_dy = y - w->r.y;
}

static void on_press(int x, int y)
{
    uint32_t now = timer_ticks();
    int dbl = now - last_click_tick < DOUBLE_CLICK_TICKS &&
              x - last_click_x < 6 && last_click_x - x < 6 &&
              y - last_click_y < 6 && last_click_y - y < 6;
    last_click_tick = dbl ? 0 : now;        /* trzecie klikniecie nie jest znow podwojne */
    last_click_x = x;
    last_click_y = y;

    if (menu_open) {
        int item = menu_item_at(x, y);
        struct rect m = menu_rect(), s = start_rect();
        set_menu(0);
        if (rect_contains(&m, x, y)) {
            if (item >= 0)
                menu_action(item);
            return;
        }
        if (rect_contains(&s, x, y))
            return;                         /* Start zamyka otwarte menu */
    }

    if (y >= H - TASKBAR_H) {               /* pasek zadan */
        struct rect s = start_rect();
        if (rect_contains(&s, x, y)) {
            set_menu(1);
            return;
        }
        struct window *t = task_at(x, y);
        if (t && focused() == t)
            minimize(t);                    /* jak w Windows: klik w aktywne okno je chowa */
        else if (t)
            focus(t);
        return;
    }

    for (int i = count - 1; i >= 0; i--) {  /* od okna na wierzchu */
        struct window *w = order[i];
        if (w->minimized || !rect_contains(&w->r, x, y))
            continue;
        focus(w);
        int edges = edges_at(w, x, y);
        if (edges) {                        /* chwycona krawedz albo naroznik */
            resizing = w;
            resize_edges = edges;
            resize_start = w->r;
            resize_mx = x;
            resize_my = y;
            return;
        }
        struct rect c = close_rect(w), m = minimize_rect(w), mx = maximize_rect(w);
        if (rect_contains(&c, x, y)) {
            gui_close(w);
        } else if (rect_contains(&m, x, y)) {
            minimize(w);
        } else if (rect_contains(&mx, x, y)) {
            toggle_maximize(w);
        } else if (y < w->r.y + TITLE_H) {
            if (dbl) {                      /* podwojne klikniecie w pasek tytulu */
                toggle_maximize(w);
            } else if (w->maximized) {      /* przesuniecie myszy odklei je od ekranu */
                unsnap = w;
                unsnap_x = x;
                unsnap_y = y;
            } else {
                dragging = w;
                drag_dx = x - w->r.x;
                drag_dy = y - w->r.y;
            }
        } else if (w->app->click) {
            struct rect client = client_rect(w);
            if (rect_contains(&client, x, y)) {
                w->app->click(w, x - client.x, y - client.y, dbl);
                if (w->used && w->app->drag)
                    capture = w;
            }
        }
        return;
    }

    int hit = -1;                           /* pulpit */
    for (int i = 0; i < DESK_COUNT; i++) {
        struct rect r = icon_rect(i);
        if (rect_contains(&r, x, y))
            hit = i;
    }
    select_icon(hit);
    if (hit >= 0 && dbl)
        desk[hit].open();
}

static struct rect hot_rect(void)
{
    struct rect none = { 0, 0, 0, 0 };
    switch (hot) {
    case HOT_MINIMIZE: return minimize_rect(hot_win);
    case HOT_MAXIMIZE: return maximize_rect(hot_win);
    case HOT_CLOSE:    return close_rect(hot_win);
    case HOT_TASK:     return task_button_of(hot_win);
    case HOT_START:    return start_rect();
    }
    return none;
}

/* Ktory przycisk jest pod kursorem - zmiana odswieza stary i nowy */
static void update_hot(int x, int y)
{
    int kind = HOT_NONE;
    struct window *win = 0;
    struct rect m = menu_rect(), s = start_rect();
    if (dragging || resizing || capture || (menu_open && rect_contains(&m, x, y))) {
        /* trwa przeciaganie albo menu zaslania - nic nie podswietlamy */
    } else if (y >= H - TASKBAR_H) {
        if (rect_contains(&s, x, y))
            kind = HOT_START;
        else if ((win = task_at(x, y)))
            kind = HOT_TASK;
    } else {
        for (int i = count - 1; i >= 0; i--) {
            struct window *w = order[i];
            if (w->minimized || !rect_contains(&w->r, x, y))
                continue;
            struct rect a = minimize_rect(w), b = maximize_rect(w), c = close_rect(w);
            kind = rect_contains(&a, x, y) ? HOT_MINIMIZE : rect_contains(&b, x, y) ? HOT_MAXIMIZE :
                   rect_contains(&c, x, y) ? HOT_CLOSE : HOT_NONE;
            win = kind ? w : 0;
            break;
        }
    }
    if (kind == hot && win == hot_win)
        return;
    invalidate(hot_rect());
    hot = kind;
    hot_win = win;
    invalidate(hot_rect());
}

static int mouse_x, mouse_y;             /* ostatnie polozenie kursora na ekranie */

static void on_mouse_move(int x, int y)
{
    mouse_x = x;
    mouse_y = y;
    if (resizing)
        do_resize(x, y);
    if (unsnap)
        do_unsnap(x, y);
    if (capture) {
        struct rect client = client_rect(capture);
        capture->app->drag(capture, x - client.x, y - client.y, 0);
    }
    if (dragging) {
        int nx = x - drag_dx, ny = y - drag_dy;
        if (ny < 0)
            ny = 0;
        if (ny > H - TASKBAR_H - TITLE_H)
            ny = H - TASKBAR_H - TITLE_H;
        if (nx > W - 60)
            nx = W - 60;
        if (nx + dragging->r.w < 60)
            nx = 60 - dragging->r.w;
        if (nx != dragging->r.x || ny != dragging->r.y) {
            invalidate_window(dragging);
            dragging->r.x = nx;
            dragging->r.y = ny;
            invalidate_window(dragging);
        }
    }
    if (menu_open) {
        int hover = menu_item_at(x, y);
        if (hover != menu_hover) {
            if (menu_hover >= 0)
                invalidate(menu_item_rect(menu_hover));
            menu_hover = hover;
            if (hover >= 0)
                invalidate(menu_item_rect(hover));
        }
    }
    update_hot(x, y);
}

void gui_mouse_client(const struct window *w, int *x, int *y)
{
    struct rect c = gui_client_screen(w);
    *x = mouse_x - c.x;
    *y = mouse_y - c.y;
}

/* Kolko myszy trafia do okna pod kursorem (jak w Windows 10) */
static void on_wheel(int x, int y, int delta)
{
    mouse_x = x;
    mouse_y = y;
    for (int i = count - 1; i >= 0; i--) {
        struct window *w = order[i];
        if (w->minimized || !rect_contains(&w->r, x, y))
            continue;
        if (w->app->scroll)
            w->app->scroll(w, delta);
        return;
    }
}

static void on_key(int key)
{
    if (key == KEY_MOUSE_LEFT)
        return;                             /* klikniecia obslugujemy z kolejki myszy */
    struct window *w = focused();
    if (key == 27 && menu_open) {           /* Esc zamyka menu */
        set_menu(0);
        return;
    }
    if (key == 27 && w && !w->app->wants_escape) {   /* ...albo okno na wierzchu */
        gui_close(w);
        return;
    }
    if (w && w->app->key)
        w->app->key(w, key);
}

/* ---------- petla glowna ---------- */

static void render_background(void)
{
    gfx_target_background(1);
    gfx_set_clip(0);
    wallpaper_draw(gui_get_settings()->wallpaper);
    if (gui_get_settings()->watermark) {                /* znak i nazwa w prawym dolnym rogu */
        int f = font_pick(32, 1, 0, FAM_SANS), x = W - theme_text_width(f, OS_NAME) - 28, y = H - TASKBAR_H - 64;
        theme_label(f, x, y + (44 - font_height(f)) / 2, 400, OS_NAME, 0xFFFFFF, 0x0B1020);
        theme_logo(x - 56, y, 44);
    }
    gfx_target_background(0);
}

void gui_apply_settings(void)
{
    render_background();
    invalidate_all();
    gui_settings_save();
}

/* Czy z okna order[i] w kawalku r nic nie widac spod jednego z wyzszych okien */
static int covered(int i, struct rect r)
{
    struct rect v = intersect(r, order[i]->maximized ? order[i]->r : theme_shadow_bounds(order[i]->r));
    for (int j = i + 1; j < count; j++) {
        struct rect in = intersect(v, client_rect(order[j]));
        if (!order[j]->minimized && in.w == v.w && in.h == v.h)
            return 1;
    }
    return 0;
}

static void compose(void)
{
    struct rect screen = { 0, 0, W, H };
    struct rect r = intersect(dirty, screen);
    dirty.w = dirty.h = 0;
    if (r.w <= 0 || r.h <= 0)
        return;
    gfx_set_clip(&r);
    struct window *top = focused();
    int first = count - 1;                  /* okno zaslaniajace caly kawalek: nizej nic nie rysujemy */
    for (; first >= 0; first--) {
        struct rect in = intersect(r, client_rect(order[first]));
        if (!order[first]->minimized && in.w == r.w && in.h == r.h)
            break;
    }
    if (first < 0) {
        gfx_copy_background();
        draw_icons();
        first = 0;
    }
    for (int i = first; i < count; i++)
        if (!order[i]->minimized && !covered(i, r))
            draw_window(order[i], order[i] == top);
    draw_taskbar();
    if (menu_open)
        draw_menu();
    gfx_set_clip(0);
    gfx_present(&r);
}

int gui_run(void)
{
    if (!gfx_begin())
        return 0;
    W = gfx_width();
    H = gfx_height();
    gui_settings_load();
    if (!user_current()[0])
        login_run();                        /* najpierw ekran logowania */
    render_background();
    invalidate_all();

    struct mouse_event ev;
    while (mouse_poll_event(&ev))           /* stare klikniecia i klawisze nie dotycza pulpitu */
        ;
    while (keyboard_poll() >= 0)
        ;
    quit = 0;
    set_menu(0);
    dragging = 0;
    capture = 0;

    uint8_t buttons = 0;
    int mx, my, last_mx = -1, last_my = -1;
    uint32_t last_clock = (uint32_t)-1, last_shown = (uint32_t)-1;

    logout = 0;
    while (!quit) {
        if (logout) {                       /* wylogowanie: zamykamy okna i wracamy do logowania */
            logout = 0;
            for (int i = MAX_WINDOWS - 1; i >= 0; i--)
                if (windows[i].used)
                    gui_close(&windows[i]);
            user_logout();
            login_run();
            gui_settings_load();
            render_background();
            set_menu(0);
            selected_icon = -1;
            dragging = 0;
            capture = 0;
            buttons = 0;
            last_mx = last_my = -1;
            invalidate_all();
        }
        while (mouse_poll_event(&ev)) {
            if ((ev.buttons & MOUSE_LEFT) && !(buttons & MOUSE_LEFT))
                on_press(ev.x, ev.y);
            if (!(ev.buttons & MOUSE_LEFT)) {
                if (capture) {
                    struct window *cw = capture;
                    struct rect client = client_rect(cw);
                    capture = 0;
                    cw->app->drag(cw, ev.x - client.x, ev.y - client.y, 1);
                }
                dragging = 0;
                unsnap = 0;
                end_resize();
            }
            buttons = ev.buttons;
            update_hot(ev.x, ev.y);         /* okno moglo sie przesunac albo zniknac spod kursora */
        }

        mouse_position(&mx, &my);
        if (mx != last_mx || my != last_my) {
            on_mouse_move(mx, my);
            last_mx = mx;
            last_my = my;
        }

        int wheel = mouse_wheel();
        if (wheel)
            on_wheel(mx, my, wheel);

        int key;
        while ((key = keyboard_poll()) >= 0)
            on_key(key);

        /* Zegar na pasku i okna "na zywo" - 5 razy na sekunde sprawdzamy zmiane */
        uint32_t tick = timer_ticks() / (TIMER_HZ / 5);
        if (tick != last_clock) {
            last_clock = tick;
            struct rtc_time t;
            rtc_read(&t);                   /* zegar odswiezamy tylko, gdy zmienil sie napis */
            uint32_t shown = (uint32_t)(t.day * 1440 + t.hour * 60 + t.minute) * 60 +
                             (gui_get_settings()->seconds ? t.second : 0);
            if (shown != last_shown) {
                last_shown = shown;
                invalidate(tray_rect());
            }
            if (tick % 5 == 0)
                for (int i = 0; i < count; i++)
                    if (order[i]->app->live)
                        gui_redraw(order[i]);
        }

        for (int i = 0; i < MAX_WINDOWS; i++)   /* programy dzialajace w tle */
            if (windows[i].used && windows[i].app->tick)
                windows[i].app->tick(&windows[i]);

        if (dirty.w > 0 && dirty.h > 0)
            compose();
        gfx_cursor_move(mx, my);
        cpu_idle();                         /* terminale dzialaja, potem sen do przerwania */
    }

    for (int i = MAX_WINDOWS - 1; i >= 0; i--)   /* tryb tekstowy: zamykamy pulpit */
        if (windows[i].used)
            gui_close(&windows[i]);
    gfx_end();
    return 1;
}
