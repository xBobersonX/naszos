/* Okno "Konta": lista kont, dodawanie, usuwanie i zmiana hasla.
 * Dodawac i usuwac moze tylko administrator; zwykly uzytkownik moze
 * zmienic haslo wylacznie sobie (podajac stare). */

#include "gui.h"
#include "gfx.h"
#include "users.h"
#include "keyboard.h"
#include "heap.h"
#include "string.h"

#define TEXT_DARK   0x111827
#define TEXT_MUTED  0x6B7280
#define ACC_W       460
#define ACC_H       400
#define ROW_H       30
#define FIELD_H     28

enum { MODE_LIST, MODE_ADD, MODE_PASS };
enum { F_A, F_B, F_C, F_COUNT };     /* pola tekstowe w oknie dialogowym */

struct field {
    char t[USER_PASS_MAX + 1];
    int n;
};

struct accounts {
    int mode;
    int sel;
    int focus;
    int admin;                      /* pole wyboru "administrator" przy dodawaniu */
    struct field f[F_COUNT];
    char msg[64];
    int msg_ok;
};

static void clear_fields(struct accounts *a)
{
    memset(a->f, 0, sizeof(a->f));
    a->focus = F_A;
    a->admin = 0;
}

static void set_msg(struct accounts *a, const char *s, int ok)
{
    ksnprintf(a->msg, sizeof(a->msg), "%s", s);
    a->msg_ok = ok;
}

static void button(struct rect r, const char *label)
{
    gfx_gradient(r.x, r.y, r.w, r.h, 0xFFFFFF, 0xD1D5DB);
    gfx_frame(r.x, r.y, r.w, r.h, 0x6B7280);
    gfx_text(r.x + (r.w - gfx_text_width(label)) / 2, r.y + (r.h - 16) / 2, label, TEXT_DARK);
}

static void field(struct rect r, const struct field *f, int masked, int active)
{
    gfx_fill(r.x, r.y, r.w, r.h, 0xFFFFFF);
    gfx_frame(r.x, r.y, r.w, r.h, active ? gui_accent_color() : 0x6B7280);
    int x = r.x + 8;
    if (masked) {
        static const int16_t rr[4] = { 3, 3, 3, 3 };
        for (int i = 0; i < f->n; i++, x += 11)
            gfx_fill_round(x, r.y + (r.h - 7) / 2, 7, 7, rr, TEXT_DARK);
    } else {
        gfx_text(x, r.y + (r.h - 16) / 2, f->t, TEXT_DARK);
        x += gfx_text_width(f->t);
    }
    if (active)
        gfx_fill(x + 1, r.y + 5, 2, r.h - 10, TEXT_DARK);
}

/* ---------- geometria (wzgledem obszaru roboczego a) ---------- */

static struct rect row_rect(struct rect a, int i)
{
    struct rect r = { a.x + 16, a.y + 44 + i * ROW_H, a.w - 32, ROW_H - 2 };
    return r;
}

static struct rect btn_rect(struct rect a, int i)       /* 0 Dodaj, 1 Usun, 2 Haslo */
{
    struct rect r = { a.x + 16 + i * 106, a.y + a.h - 50, 98, 32 };
    return r;
}

static struct rect dlg_rect(struct rect a)
{
    struct rect r = { a.x + 40, a.y + 50, a.w - 80, 270 };
    return r;
}

static struct rect dlg_field(struct rect a, int i)
{
    struct rect d = dlg_rect(a);
    struct rect r = { d.x + 20, d.y + 56 + i * 56, d.w - 40, FIELD_H };
    return r;
}

static struct rect dlg_ok(struct rect a)
{
    struct rect d = dlg_rect(a);
    struct rect r = { d.x + 20, d.y + d.h - 48, 100, 32 };
    return r;
}

static struct rect dlg_cancel(struct rect a)
{
    struct rect d = dlg_rect(a);
    struct rect r = { d.x + 132, d.y + d.h - 48, 100, 32 };
    return r;
}

static struct rect dlg_check(struct rect a)
{
    struct rect d = dlg_rect(a);
    struct rect r = { d.x + 20, d.y + 56 + 2 * 56 - 6, d.w - 40, 22 };
    return r;
}

/* Liczba pol i podpisy zaleznie od trybu; przy zmianie wlasnego hasla jest "stare haslo" */
static int changing_own(const struct accounts *a)
{
    const struct user *u = users_get(a->sel);
    return u && strcmp(u->name, user_current()) == 0;
}

static int field_count(const struct accounts *a)
{
    if (a->mode == MODE_ADD)
        return 2;
    return changing_own(a) ? 2 : 1;
}

static void accounts_draw(struct window *w, struct rect c)
{
    struct accounts *a = w->state;
    gfx_fill(c.x, c.y, c.w, c.h, 0xF3F4F6);
    char line[64];
    ksnprintf(line, sizeof(line), "Zalogowany: %s", user_current()[0] ? user_current() : "(konsola)");
    gfx_text(c.x + 16, c.y + 14, line, TEXT_MUTED);

    for (int i = 0; i < users_count(); i++) {
        const struct user *u = users_get(i);
        struct rect r = row_rect(c, i);
        gfx_fill(r.x, r.y, r.w, r.h, i == a->sel ? gui_accent_color() : 0xFFFFFF);
        gfx_frame(r.x, r.y, r.w, r.h, 0xD1D5DB);
        uint32_t fg = i == a->sel ? 0xFFFFFF : TEXT_DARK;
        gfx_text(r.x + 12, r.y + (r.h - 16) / 2, u->name, fg);
        const char *role = u->admin ? "administrator" : "uzytkownik";
        gfx_text(r.x + r.w - 12 - gfx_text_width(role), r.y + (r.h - 16) / 2, role,
                 i == a->sel ? 0xE5E7EB : TEXT_MUTED);
    }
    button(btn_rect(c, 0), "Dodaj");
    button(btn_rect(c, 1), "Usun");
    button(btn_rect(c, 2), "Zmien haslo");
    if (a->msg[0])
        gfx_text(c.x + 16, c.y + c.h - 76, a->msg, a->msg_ok ? 0x15803D : 0xB91C1C);

    if (a->mode == MODE_LIST)
        return;

    struct rect d = dlg_rect(c);
    gfx_darken(d.x + 5, d.y + 5, d.w, d.h);
    gfx_fill(d.x, d.y, d.w, d.h, 0xFFFFFF);
    gfx_frame(d.x, d.y, d.w, d.h, 0x4B5563);
    gfx_gradient(d.x + 1, d.y + 1, d.w - 2, 30, gui_accent_color(), gui_accent_dark());
    if (a->mode == MODE_ADD) {
        gfx_text(d.x + 12, d.y + 8, "Nowe konto", 0xFFFFFF);
        gfx_text(d.x + 20, d.y + 40 - 2 - 0, "", TEXT_MUTED);
        static const char *const lab[2] = { "Nazwa", "Haslo" };
        for (int i = 0; i < 2; i++) {
            struct rect r = dlg_field(c, i);
            gfx_text(r.x, r.y - 18, lab[i], TEXT_MUTED);
            field(r, &a->f[i], i == 1, a->focus == i);
        }
        struct rect ck = dlg_check(c);
        gfx_frame(ck.x, ck.y + 22 - 18, 16, 16, 0x6B7280);
        if (a->admin)
            gfx_fill(ck.x + 3, ck.y + 22 - 15, 10, 10, gui_accent_color());
        gfx_text(ck.x + 26, ck.y + 22 - 18, "Administrator", TEXT_DARK);
    } else {
        const struct user *u = users_get(a->sel);
        ksnprintf(line, sizeof(line), "Haslo - %s", u ? u->name : "?");
        gfx_text(d.x + 12, d.y + 8, line, 0xFFFFFF);
        int own = changing_own(a);
        int n = field_count(a);
        for (int i = 0; i < n; i++) {
            struct rect r = dlg_field(c, i);
            gfx_text(r.x, r.y - 18, own && i == 0 ? "Stare haslo" : "Nowe haslo", TEXT_MUTED);
            field(r, &a->f[i], 1, a->focus == i);
        }
    }
    button(dlg_ok(c), "OK");
    button(dlg_cancel(c), "Anuluj");
}

/* ---------- akcje ---------- */

static void finish(struct window *w, int err, const char *ok_text)
{
    struct accounts *a = w->state;
    if (err) {
        set_msg(a, users_strerror(err), 0);
        return;                              /* okno dialogowe zostaje - mozna poprawic */
    }
    set_msg(a, ok_text, 1);
    a->mode = MODE_LIST;
    clear_fields(a);
    if (a->sel >= users_count())
        a->sel = users_count() - 1;
    if (a->sel < 0)
        a->sel = 0;
}

static void submit(struct window *w)
{
    struct accounts *a = w->state;
    if (a->mode == MODE_ADD) {
        finish(w, users_add(a->f[F_A].t, a->f[F_B].t, a->admin), "Konto utworzone");
    } else {
        const struct user *u = users_get(a->sel);
        if (!u)
            return;
        int own = changing_own(a);
        const struct field *nw = &a->f[own ? F_B : F_A];
        if (own && users_check(u->name, a->f[F_A].t) != USER_OK) {
            set_msg(a, "Stare haslo jest zle", 0);
            return;
        }
        finish(w, users_set_password(u->name, nw->t), "Haslo zmienione");
    }
}

static void open_dialog(struct window *w, int mode)
{
    struct accounts *a = w->state;
    a->msg[0] = 0;
    clear_fields(a);
    a->mode = mode;
    gui_redraw(w);
}

static void accounts_click(struct window *w, int x, int y, int dbl)
{
    (void)dbl;
    struct accounts *a = w->state;
    struct rect c = gui_client_size(w);
    struct rect r;
    if (a->mode != MODE_LIST) {
        int n = field_count(a);
        for (int i = 0; i < n; i++) {
            r = dlg_field(c, i);
            if (rect_contains(&r, x, y))
                a->focus = i;
        }
        r = dlg_check(c);
        if (a->mode == MODE_ADD && rect_contains(&r, x, y))
            a->admin = !a->admin;
        r = dlg_ok(c);
        if (rect_contains(&r, x, y))
            submit(w);
        r = dlg_cancel(c);
        if (rect_contains(&r, x, y)) {
            a->mode = MODE_LIST;
            clear_fields(a);
        }
        gui_redraw(w);
        return;
    }
    for (int i = 0; i < users_count(); i++) {
        r = row_rect(c, i);
        if (rect_contains(&r, x, y)) {
            a->sel = i;
            a->msg[0] = 0;
        }
    }
    const struct user *u = users_get(a->sel);
    r = btn_rect(c, 0);
    if (rect_contains(&r, x, y)) {
        if (!user_is_admin())
            set_msg(a, "Tylko administrator moze dodawac konta", 0);
        else
            open_dialog(w, MODE_ADD);
    }
    r = btn_rect(c, 1);
    if (rect_contains(&r, x, y) && u) {
        if (!user_is_admin())
            set_msg(a, "Tylko administrator moze usuwac konta", 0);
        else if (strcmp(u->name, user_current()) == 0)
            set_msg(a, "Nie mozna usunac wlasnego konta", 0);
        else {
            char name[USER_NAME_MAX + 1];
            strcpy(name, u->name);
            finish(w, users_remove(name), "Konto usuniete");
        }
    }
    r = btn_rect(c, 2);
    if (rect_contains(&r, x, y) && u) {
        if (!user_is_admin() && !changing_own(a))
            set_msg(a, "Mozesz zmienic tylko swoje haslo", 0);
        else
            open_dialog(w, MODE_PASS);
    }
    gui_redraw(w);
}

static void accounts_key(struct window *w, int key)
{
    struct accounts *a = w->state;
    if (a->mode == MODE_LIST) {
        if (key == 27)
            gui_close(w);
        else if (key == KEY_UP && a->sel > 0)
            a->sel--;
        else if (key == KEY_DOWN && a->sel < users_count() - 1)
            a->sel++;
        gui_redraw(w);
        return;
    }
    int n = field_count(a);
    struct field *f = &a->f[a->focus];
    if (key == 27) {
        a->mode = MODE_LIST;
        clear_fields(a);
    } else if (key == '\n') {
        if (a->focus < n - 1)
            a->focus++;
        else
            submit(w);
    } else if (key == '\t' || key == KEY_DOWN) {
        a->focus = (a->focus + 1) % n;
    } else if (key == KEY_UP) {
        a->focus = (a->focus + n - 1) % n;
    } else if (key == '\b') {
        if (f->n > 0)
            f->t[--f->n] = 0;
    } else if (key >= 32 && key < 127) {
        int limit = (a->mode == MODE_ADD && a->focus == F_A) ? USER_NAME_MAX : USER_PASS_MAX;
        int okc = (key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') ||
                  key == '_';
        if (f->n < limit && (okc || !(a->mode == MODE_ADD && a->focus == F_A))) {
            f->t[f->n++] = (char)key;
            f->t[f->n] = 0;
        }
    }
    gui_redraw(w);
}

static void accounts_destroy(struct window *w)
{
    struct accounts *a = w->state;
    memset(a, 0, sizeof(*a));                /* hasla nie zostaja w pamieci */
    kfree(a);
}

static const struct app accounts_app = {
    .draw = accounts_draw, .click = accounts_click, .key = accounts_key, .destroy = accounts_destroy,
    .wants_escape = 1, .min_w = ACC_W, .min_h = ACC_H,
};

void app_open_accounts(void)
{
    struct accounts *a = kzalloc(sizeof(*a));
    if (!a)
        return;
    if (!gui_open(&accounts_app, "Konta", ACC_W, ACC_H, a))
        kfree(a);
}
