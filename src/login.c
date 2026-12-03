/* Ekran logowania i kreator pierwszego konta. Dziala na pelnym ekranie,
 * zanim pokaze sie pulpit (i po wylogowaniu). Wymaga wlaczonej grafiki
 * (gfx_begin) - patrz gui_run().
 *
 * Kolory, przyciski i pola biora sie z motywu (theme.c), tu sa tylko rozmiary. */

#include "login.h"
#include "users.h"
#include "gui.h"
#include "gfx.h"
#include "mouse.h"
#include "keyboard.h"
#include "thread.h"
#include "timer.h"
#include "power.h"
#include "string.h"
#include "kernel.h"
#include "theme.h"

/* ---------- wyglad ---------- */
#define LG_TILE_W        132
#define LG_TILE_H        176
#define LG_TILE_GAP      16
#define LG_AVATAR        84            /* srednica obrazka z inicjalem */
#define LG_FIELD_W       230
#define LG_FIELD_H       32
#define LG_BTN_W         92
#define LG_PANEL_W       400           /* panel kreatora */
#define LG_PANEL_H       352

/* ---------- stan ---------- */
enum { FIELD_NAME, FIELD_PASS, FIELD_PASS2, FIELD_COUNT };

struct field {
    char t[USER_PASS_MAX + 1];
    int n;
};

static int W, H;
static int wizard;                      /* 1 = nie ma kont - tworzymy pierwsze */
static int sel;                         /* wybrany kafelek */
static int focus;                       /* aktywne pole (w kreatorze: 0..2, przy logowaniu: FIELD_PASS) */
static struct field fld[FIELD_COUNT];
static char message[64];
static int need_draw;

static void clear_fields(void)
{
    memset(fld, 0, sizeof(fld));
}

static void set_message(const char *s)
{
    ksnprintf(message, sizeof(message), "%s", s);
    need_draw = 1;
}

/* ---------- geometria ---------- */

static struct rect tile_rect(int i)
{
    int n = users_count();
    int total = n * LG_TILE_W + (n - 1) * LG_TILE_GAP;
    struct rect r = { (W - total) / 2 + i * (LG_TILE_W + LG_TILE_GAP), H / 2 - LG_TILE_H - 10, LG_TILE_W, LG_TILE_H };
    return r;
}

static struct rect login_field_rect(void)
{
    int total = LG_FIELD_W + 8 + LG_BTN_W;
    struct rect r = { (W - total) / 2, H / 2 + 20, LG_FIELD_W, LG_FIELD_H };
    return r;
}

static struct rect login_button_rect(void)
{
    struct rect f = login_field_rect();
    struct rect r = { f.x + f.w + 8, f.y, LG_BTN_W, LG_FIELD_H };
    return r;
}

static struct rect panel_rect(void)
{
    struct rect r = { (W - LG_PANEL_W) / 2, (H - LG_PANEL_H) / 2, LG_PANEL_W, LG_PANEL_H };
    return r;
}

static struct rect wiz_field_rect(int i)
{
    struct rect p = panel_rect();
    struct rect r = { p.x + 24, p.y + 100 + i * 62, p.w - 48, LG_FIELD_H };
    return r;
}

static struct rect wiz_button_rect(void)
{
    struct rect p = panel_rect();
    struct rect r = { p.x + 24, p.y + p.h - 52, p.w - 48, 34 };
    return r;
}

static struct rect power_rect(int i)       /* przyciski na dole: 0 = restart, 1 = wylacz */
{
    struct rect r = { W - 20 - (2 - i) * 178 + 8, H - 52, 170, 32 };
    return r;
}

/* ---------- rysowanie ---------- */

static void draw_background(void)
{
    gfx_copy_background();               /* tapeta policzona w login_run() */
}

static void draw_power_buttons(void)
{
    theme_push(power_rect(0), "Uruchom ponownie", PUSH_NORMAL);
    theme_push(power_rect(1), "Wyłącz", PUSH_NORMAL);
}

/* Logo i nazwa nad panelem (gdy starczy miejsca) */
static void draw_brand(int panel_y)
{
    int f = font_pick(48, 1, 0, FAM_SANS), tw = theme_text_width(f, OS_NAME);
    if (panel_y < 90)
        return;
    int x = (W - tw - 76) / 2, y = panel_y / 2 - 30;
    theme_logo(x, y, 60);
    theme_label(f, x + 76, y + (60 - font_height(f)) / 2, tw, OS_NAME, 0xFFFFFF, 0x0B1020);
}

static void draw_wizard(void)
{
    struct rect p = panel_rect();
    draw_brand(p.y);
    theme_panel(p, "Witaj w " OS_NAME "!");
    ui_text(p.x + 24, p.y + 46, "Utwórz pierwsze konto (administrator).", theme->text);
    static const char *const labels[FIELD_COUNT] = { "Nazwa użytkownika", "Hasło", "Powtórz hasło" };
    for (int i = 0; i < FIELD_COUNT; i++) {
        struct rect r = wiz_field_rect(i);
        ui_text(r.x, r.y - 20, labels[i], theme->text_dim);
        theme_input(r, fld[i].t, i != FIELD_NAME, focus == i);
    }
    theme_push(wiz_button_rect(), "Utwórz konto", PUSH_MAIN);
    if (message[0])
        ui_text(p.x + 24, p.y + p.h - 78, message, theme->text_error);
}

static void draw_login(void)
{
    int n = users_count();
    struct rect f = login_field_rect(), b = login_button_rect(), first = tile_rect(0);
    struct rect p = { (first.x < f.x ? first.x : f.x) - 28, first.y - theme->title_h - 14, 0, 0 };
    p.w = W - 2 * p.x;
    p.h = f.y + LG_FIELD_H + 48 - p.y;
    draw_brand(p.y);
    theme_panel(p, n > 1 ? "Kto dziś korzysta z komputera?" : "Zaloguj się");
    for (int i = 0; i < n; i++) {
        struct rect t = tile_rect(i);
        const struct user *u = users_get(i);
        if (i == sel)
            theme_select(t, 10);
        theme_avatar(t.x + (t.w - LG_AVATAR) / 2, t.y + 20, LG_AVATAR, u->name);
        struct rect line = { t.x, t.y + LG_AVATAR + 32, t.w, 22 };
        theme_text_center(FONT_BOLD, line, u->name, i == sel ? theme->title_text : theme->text);
        line.y += 22;
        theme_text_center(FONT_SMALL, line, u->admin ? "administrator" : "użytkownik",
                          i == sel ? theme->title_text : theme->text_dim);
    }
    ui_text(f.x, f.y - 20, "Hasło", theme->text_dim);
    theme_input(f, fld[FIELD_PASS].t, 1, 1);
    theme_push(b, "Zaloguj", PUSH_MAIN);
    struct rect line = { p.x, f.y + LG_FIELD_H + 12, p.w, 20 };
    theme_text_center(FONT_REGULAR, line, message, theme->text_error);
}

static void draw_all(void)
{
    struct rect all = { 0, 0, W, H };
    gfx_set_clip(0);
    draw_background();
    if (wizard)
        draw_wizard();
    else
        draw_login();
    draw_power_buttons();
    gfx_present(&all);
    need_draw = 0;
}

/* ---------- akcje ---------- */

static int try_login(void)
{
    const struct user *u = users_get(sel);
    if (!u)
        return 0;
    if (users_check(u->name, fld[FIELD_PASS].t) == USER_OK) {
        user_login(u->name);
        return 1;
    }
    fld[FIELD_PASS].t[0] = 0;
    fld[FIELD_PASS].n = 0;
    timer_sleep(700);                    /* zgadywanie hasel nie moze byc szybkie */
    set_message("Złe hasło - spróbuj jeszcze raz");
    return 0;
}

static int try_create(void)
{
    if (!users_name_ok(fld[FIELD_NAME].t)) {
        set_message("Nazwa: 1-16 znaków, litery, cyfry, _");
        focus = FIELD_NAME;
        return 0;
    }
    if (fld[FIELD_PASS].n < 1) {
        set_message("Hasło nie może być puste");
        focus = FIELD_PASS;
        return 0;
    }
    if (strcmp(fld[FIELD_PASS].t, fld[FIELD_PASS2].t) != 0) {
        set_message("Hasła nie są takie same");
        fld[FIELD_PASS2].t[0] = 0;
        fld[FIELD_PASS2].n = 0;
        focus = FIELD_PASS2;
        return 0;
    }
    int err = users_add(fld[FIELD_NAME].t, fld[FIELD_PASS].t, 1);
    if (err) {
        set_message(users_strerror(err));
        return 0;
    }
    user_login(fld[FIELD_NAME].t);
    return 1;
}

static int on_key(int key)
{
    struct field *f = &fld[wizard ? focus : FIELD_PASS];
    if (key == '\n' || key == '\r') {
        if (!wizard)
            return try_login();
        if (focus < FIELD_PASS2) {
            focus++;
            need_draw = 1;
            return 0;
        }
        return try_create();
    }
    if (key == '\t' || key == KEY_DOWN) {
        if (wizard) {
            focus = (focus + 1) % FIELD_COUNT;
            need_draw = 1;
        }
        return 0;
    }
    if (key == KEY_UP) {
        if (wizard) {
            focus = (focus + FIELD_COUNT - 1) % FIELD_COUNT;
            need_draw = 1;
        }
        return 0;
    }
    if (!wizard && (key == KEY_LEFT || key == KEY_RIGHT)) {
        int n = users_count();
        sel = (sel + (key == KEY_RIGHT ? 1 : n - 1)) % n;
        clear_fields();
        message[0] = 0;
        need_draw = 1;
        return 0;
    }
    if (key == '\b') {
        if (f->n > 0)
            f->t[--f->n] = 0;
        message[0] = 0;
        need_draw = 1;
        return 0;
    }
    if (key >= 32 && key < 127) {
        int limit = (wizard && focus == FIELD_NAME) ? USER_NAME_MAX : USER_PASS_MAX;
        if (wizard && focus == FIELD_NAME && !((key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z') ||
                                              (key >= '0' && key <= '9') || key == '_'))
            return 0;
        if (f->n < limit) {
            f->t[f->n++] = (char)key;
            f->t[f->n] = 0;
        }
        message[0] = 0;
        need_draw = 1;
    }
    return 0;
}

static int on_click(int x, int y)
{
    struct rect r = power_rect(0);
    if (rect_contains(&r, x, y)) {
        gfx_end();
        system_reboot();
    }
    r = power_rect(1);
    if (rect_contains(&r, x, y)) {
        gfx_end();
        system_shutdown();
    }
    if (wizard) {
        for (int i = 0; i < FIELD_COUNT; i++) {
            r = wiz_field_rect(i);
            if (rect_contains(&r, x, y) && focus != i) {
                focus = i;
                need_draw = 1;
            }
        }
        r = wiz_button_rect();
        if (rect_contains(&r, x, y))
            return try_create();
        return 0;
    }
    for (int i = 0; i < users_count(); i++) {
        r = tile_rect(i);
        if (rect_contains(&r, x, y) && sel != i) {
            sel = i;
            clear_fields();
            message[0] = 0;
            need_draw = 1;
        }
    }
    r = login_button_rect();
    if (rect_contains(&r, x, y))
        return try_login();
    return 0;
}

void login_run(void)
{
    W = gfx_width();
    H = gfx_height();
    wizard = users_count() == 0;
    sel = 0;
    focus = FIELD_NAME;
    clear_fields();
    message[0] = 0;
    need_draw = 1;
    gfx_set_clip(0);
    gfx_target_background(1);
    wallpaper_draw(gui_get_settings()->wallpaper);
    gfx_target_background(0);

    struct mouse_event ev;
    while (mouse_poll_event(&ev))
        ;
    while (keyboard_poll() >= 0)
        ;
    uint8_t buttons = 0;
    int mx, my, last_mx = -1, last_my = -1;
    for (;;) {
        while (mouse_poll_event(&ev)) {
            if ((ev.buttons & MOUSE_LEFT) && !(buttons & MOUSE_LEFT) && on_click(ev.x, ev.y))
                goto done;
            buttons = ev.buttons;
        }
        int key;
        while ((key = keyboard_poll()) >= 0)
            if (key != KEY_MOUSE_LEFT && on_key(key))
                goto done;
        if (need_draw)
            draw_all();
        mouse_position(&mx, &my);
        if (mx != last_mx || my != last_my || need_draw) {
            gfx_cursor_move(mx, my);
            last_mx = mx;
            last_my = my;
        }
        cpu_idle();
    }
done:
    clear_fields();                      /* hasla nie zostaja w pamieci */
}
