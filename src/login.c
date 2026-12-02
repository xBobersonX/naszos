/* Ekran logowania i kreator pierwszego konta. Dziala na pelnym ekranie,
 * zanim pokaze sie pulpit (i po wylogowaniu). Wymaga wlaczonej grafiki
 * (gfx_begin) - patrz gui_run().
 *
 * Caly wyglad (kolory, rozmiary) jest w stalych ponizej - latwo go potem
 * przestylowac (np. pod XP albo Windows 10), nie ruszajac logiki. */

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

/* ---------- wyglad ---------- */
#define LG_TITLE_SCALE   3
#define LG_TILE_W        132
#define LG_TILE_H        176
#define LG_TILE_GAP      16
#define LG_AVATAR        84            /* srednica kolka z inicjalem */
#define LG_FIELD_W       230
#define LG_FIELD_H       32
#define LG_BTN_W         92
#define LG_PANEL_W       400           /* panel kreatora */
#define LG_PANEL_H       330
#define LG_TEXT          0xFFFFFF
#define LG_TEXT_MUTED    0xC7CCD6
#define LG_ERROR         0xFF8A80
#define LG_FIELD_BG      0xFFFFFF
#define LG_FIELD_FG      0x111827
#define LG_FIELD_BORDER  0x6B7280
#define LG_PANEL_BG      0x1F2937
#define LG_PANEL_BORDER  0x4B5563
static const uint32_t lg_avatar_colors[6] = { 0x2563EB, 0x16A34A, 0xDC2626, 0x9333EA, 0xEA580C, 0x0D9488 };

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
    struct rect r = { W - 20 - (2 - i) * 158 + 8, H - 52, 150, 32 };
    return r;
}

/* ---------- rysowanie ---------- */

static void draw_button(struct rect r, const char *label)
{
    gfx_gradient(r.x, r.y, r.w, r.h, 0xFFFFFF, 0xD1D5DB);
    gfx_frame(r.x, r.y, r.w, r.h, LG_FIELD_BORDER);
    gfx_text(r.x + (r.w - gfx_text_width(label)) / 2, r.y + (r.h - 16) / 2, label, LG_FIELD_FG);
}

static void draw_centered(int y, const char *s, uint32_t color)
{
    gfx_text((W - gfx_text_width(s)) / 2, y, s, color);
}

static void draw_field(struct rect r, const struct field *f, int masked, int active)
{
    gfx_fill(r.x, r.y, r.w, r.h, LG_FIELD_BG);
    gfx_frame(r.x, r.y, r.w, r.h, active ? gui_accent_color() : LG_FIELD_BORDER);
    if (active)
        gfx_frame(r.x + 1, r.y + 1, r.w - 2, r.h - 2, gui_accent_color());
    int x = r.x + 10;
    if (masked) {
        static const int16_t round4[4] = { 4, 4, 4, 4 };
        for (int i = 0; i < f->n; i++) {
            gfx_fill_round(x, r.y + (r.h - 8) / 2, 8, 8, round4, LG_FIELD_FG);
            x += 12;
        }
    } else {
        gfx_text(x, r.y + (r.h - 16) / 2, f->t, LG_FIELD_FG);
        x += gfx_text_width(f->t);
    }
    if (active)
        gfx_fill(x + 1, r.y + 6, 2, r.h - 12, LG_FIELD_FG);       /* kursor tekstu */
}

static void draw_avatar(int cx, int cy, int d, const char *name, uint32_t color)
{
    int16_t rr[4] = { (int16_t)(d / 2), (int16_t)(d / 2), (int16_t)(d / 2), (int16_t)(d / 2) };
    gfx_fill_round(cx - d / 2, cy - d / 2, d, d, rr, color);
    char s[2] = { name[0] >= 'a' && name[0] <= 'z' ? (char)(name[0] - 32) : name[0], 0 };
    int tw = gfx_text_width(s) * 3;
    gfx_text_scaled(cx - tw / 2, cy - 24, s, 0xFFFFFF, 3);
}

static uint32_t avatar_color(const char *name)
{
    unsigned h = 0;
    for (const char *p = name; *p; p++)
        h = h * 31 + (unsigned char)*p;
    return lg_avatar_colors[h % 6];
}

static void draw_background(void)
{
    const struct wallpaper *wp = &gui_wallpapers[gui_get_settings()->wallpaper];
    gfx_gradient(0, 0, W, H, wp->top, wp->bottom);
    gfx_darken(0, 0, W, H);
}

static void draw_power_buttons(void)
{
    draw_button(power_rect(0), "Uruchom ponownie");
    draw_button(power_rect(1), "Wylacz");
}

static void draw_wizard(void)
{
    struct rect p = panel_rect();
    gfx_darken(p.x + 6, p.y + 6, p.w, p.h);
    gfx_fill(p.x, p.y, p.w, p.h, LG_PANEL_BG);
    gfx_frame(p.x, p.y, p.w, p.h, LG_PANEL_BORDER);
    gfx_gradient(p.x + 1, p.y + 1, p.w - 2, 64, gui_accent_color(), gui_accent_dark());
    gfx_text_scaled(p.x + 24, p.y + 8, "Witaj!", LG_TEXT, 2);
    gfx_text(p.x + 24, p.y + 42, "Utworz pierwsze konto (admin).", LG_TEXT);
    static const char *const labels[FIELD_COUNT] = { "Nazwa uzytkownika", "Haslo", "Powtorz haslo" };
    for (int i = 0; i < FIELD_COUNT; i++) {
        struct rect r = wiz_field_rect(i);
        gfx_text(r.x, r.y - 20, labels[i], LG_TEXT_MUTED);
        draw_field(r, &fld[i], i != FIELD_NAME, focus == i);
    }
    draw_button(wiz_button_rect(), "Utworz konto");
    if (message[0])
        gfx_text(p.x + 24, p.y + p.h - 76, message, LG_ERROR);
}

static void draw_login(void)
{
    int n = users_count();
    for (int i = 0; i < n; i++) {
        struct rect t = tile_rect(i);
        const struct user *u = users_get(i);
        if (i == sel) {
            gfx_lighten(t.x, t.y, t.w, t.h);
            gfx_frame(t.x, t.y, t.w, t.h, gui_accent_color());
        }
        draw_avatar(t.x + t.w / 2, t.y + 24 + LG_AVATAR / 2, LG_AVATAR, u->name, avatar_color(u->name));
        int nw = gfx_text_width(u->name);
        gfx_text(t.x + (t.w - nw) / 2, t.y + LG_AVATAR + 40, u->name, LG_TEXT);
        const char *role = u->admin ? "administrator" : "uzytkownik";
        gfx_text(t.x + (t.w - gfx_text_width(role)) / 2, t.y + LG_AVATAR + 60, role, LG_TEXT_MUTED);
    }
    gfx_text_scaled((W - gfx_text_width(OS_NAME) * LG_TITLE_SCALE) / 2, 40, OS_NAME, LG_TEXT, LG_TITLE_SCALE);
    struct rect f = login_field_rect();
    gfx_text(f.x, f.y - 20, "Haslo", LG_TEXT_MUTED);
    draw_field(f, &fld[FIELD_PASS], 1, 1);
    draw_button(login_button_rect(), "Zaloguj");
    if (message[0])
        draw_centered(f.y + LG_FIELD_H + 16, message, LG_ERROR);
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
    set_message("Zle haslo - sprobuj jeszcze raz");
    return 0;
}

static int try_create(void)
{
    if (!users_name_ok(fld[FIELD_NAME].t)) {
        set_message("Nazwa: 1-16 znakow, litery, cyfry, _");
        focus = FIELD_NAME;
        return 0;
    }
    if (fld[FIELD_PASS].n < 1) {
        set_message("Haslo nie moze byc puste");
        focus = FIELD_PASS;
        return 0;
    }
    if (strcmp(fld[FIELD_PASS].t, fld[FIELD_PASS2].t) != 0) {
        set_message("Hasla nie sa takie same");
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
