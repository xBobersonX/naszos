/* Konta uzytkownikow - patrz users.h */

#include "users.h"
#include "crypto.h"
#include "fs.h"
#include "storage.h"
#include "string.h"

#define USERS_FILE   "/etc/users"
#define SALT_LEN     16
#define HASH_ROUNDS  2000
#define LINE_LEN     (USER_NAME_MAX + 3 + 2 * SALT_LEN + 1 + 64 + 1)

struct account {
    struct user u;
    uint8_t salt[SALT_LEN];
    uint8_t hash[32];
};

static struct account acc[USER_MAX];
static int nacc;
static char current[USER_NAME_MAX + 1];

/* sha256(sol | haslo), potem wielokrotnie sha256(poprzedni | sol | haslo) */
static void make_hash(const uint8_t *salt, const char *pass, uint8_t out[32])
{
    uint8_t buf[32 + SALT_LEN + USER_PASS_MAX];
    size_t plen = strlen(pass);
    memcpy(buf + 32, salt, SALT_LEN);
    memcpy(buf + 32 + SALT_LEN, pass, plen);
    sha256(buf + 32, SALT_LEN + plen, out);
    for (int i = 0; i < HASH_ROUNDS; i++) {
        memcpy(buf, out, 32);
        sha256(buf, 32 + SALT_LEN + plen, out);
    }
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int from_hex(const char *s, uint8_t *out, int n)
{
    for (int i = 0; i < n; i++) {
        int a = hex_val(s[2 * i]), b = hex_val(s[2 * i + 1]);
        if (a < 0 || b < 0)
            return 0;
        out[i] = (uint8_t)(a * 16 + b);
    }
    return 1;
}

static void to_hex(const uint8_t *in, int n, char *out)
{
    static const char d[] = "0123456789abcdef";
    for (int i = 0; i < n; i++) {
        out[2 * i] = d[in[i] >> 4];
        out[2 * i + 1] = d[in[i] & 15];
    }
}

int users_name_ok(const char *name)
{
    size_t n = strlen(name);
    if (n < 1 || n > USER_NAME_MAX)
        return 0;
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
            return 0;
    }
    return 1;
}

void users_load(void)
{
    nacc = 0;
    struct fs_node *f;
    if (fs_lookup(fs_root(), USERS_FILE, &f) != FS_OK || f->is_dir || !f->data)
        return;
    const char *p = f->data, *end = f->data + f->size;
    while (p < end && nacc < USER_MAX) {
        const char *line = p;
        while (p < end && *p != '\n')
            p++;
        size_t len = (size_t)(p - line);
        p++;
        /* nazwa:r:sol(32 znaki):hash(64 znaki) */
        const char *c1 = line;
        while (c1 < line + len && *c1 != ':')
            c1++;
        size_t nlen = (size_t)(c1 - line);
        if (nlen < 1 || nlen > USER_NAME_MAX || len != nlen + 3 + 2 * SALT_LEN + 1 + 64)
            continue;
        if (c1[2] != ':' || c1[3 + 2 * SALT_LEN] != ':')
            continue;
        struct account *a = &acc[nacc];
        memset(a, 0, sizeof(*a));
        memcpy(a->u.name, line, nlen);
        a->u.admin = c1[1] == 'a';
        if (!from_hex(c1 + 3, a->salt, SALT_LEN) || !from_hex(c1 + 4 + 2 * SALT_LEN, a->hash, 32))
            continue;
        nacc++;
    }
}

int users_count(void) { return nacc; }

const struct user *users_get(int i)
{
    return i >= 0 && i < nacc ? &acc[i].u : 0;
}

static int find(const char *name)
{
    for (int i = 0; i < nacc; i++)
        if (strcmp(acc[i].u.name, name) == 0)
            return i;
    return -1;
}

static int save(void)
{
    char buf[USER_MAX * LINE_LEN + 1];
    int n = 0;
    for (int i = 0; i < nacc; i++) {
        size_t nl = strlen(acc[i].u.name);
        memcpy(buf + n, acc[i].u.name, nl);
        n += (int)nl;
        buf[n++] = ':';
        buf[n++] = acc[i].u.admin ? 'a' : 'u';
        buf[n++] = ':';
        to_hex(acc[i].salt, SALT_LEN, buf + n);
        n += 2 * SALT_LEN;
        buf[n++] = ':';
        to_hex(acc[i].hash, 32, buf + n);
        n += 64;
        buf[n++] = '\n';
    }
    struct fs_node *f;
    fs_create(fs_root(), "/etc", 1, 0);            /* gdy istnieje - blad ignorujemy */
    int err = fs_lookup(fs_root(), USERS_FILE, &f);
    if (err == FS_ENOENT)
        err = fs_create(fs_root(), USERS_FILE, 0, &f);
    if (err != FS_OK || fs_write(f, buf, (uint32_t)n, 0) != FS_OK)
        return USER_EIO;
    return storage_sync_if_dirty() ? USER_EIO : USER_OK;
}

static int pass_ok(const char *pass)
{
    size_t n = strlen(pass);
    return n >= 1 && n <= USER_PASS_MAX;
}

int users_add(const char *name, const char *pass, int admin)
{
    if (!users_name_ok(name))
        return USER_EBADNAME;
    if (!pass_ok(pass))
        return USER_EBADPASS;
    if (find(name) >= 0)
        return USER_EEXISTS;
    if (nacc >= USER_MAX)
        return USER_EFULL;
    struct account *a = &acc[nacc];
    memset(a, 0, sizeof(*a));
    strcpy(a->u.name, name);
    a->u.admin = admin ? 1 : 0;
    random_bytes(a->salt, SALT_LEN);
    make_hash(a->salt, pass, a->hash);
    nacc++;

    char path[FS_PATH_MAX];
    fs_create(fs_root(), "/home", 1, 0);
    ksnprintf(path, sizeof(path), "/home/%s", name);
    fs_create(fs_root(), path, 1, 0);
    int err = save();
    if (err) {
        nacc--;
        return err;
    }
    return USER_OK;
}

int users_remove(const char *name)
{
    int i = find(name);
    if (i < 0)
        return USER_ENOTFOUND;
    if (acc[i].u.admin) {
        int admins = 0;
        for (int k = 0; k < nacc; k++)
            admins += acc[k].u.admin;
        if (admins <= 1)
            return USER_ELASTADMIN;
    }
    struct account old = acc[i];
    for (int k = i; k < nacc - 1; k++)
        acc[k] = acc[k + 1];
    nacc--;
    int err = save();
    if (err) {                                   /* nie zapisalo sie - przywracamy */
        for (int k = nacc; k > i; k--)
            acc[k] = acc[k - 1];
        acc[i] = old;
        nacc++;
    }
    return err;
}

int users_set_password(const char *name, const char *pass)
{
    int i = find(name);
    if (i < 0)
        return USER_ENOTFOUND;
    if (!pass_ok(pass))
        return USER_EBADPASS;
    struct account old = acc[i];
    random_bytes(acc[i].salt, SALT_LEN);
    make_hash(acc[i].salt, pass, acc[i].hash);
    int err = save();
    if (err)
        acc[i] = old;
    return err;
}

int users_check(const char *name, const char *pass)
{
    int i = find(name);
    if (i < 0)
        return USER_ENOTFOUND;
    uint8_t h[32];
    make_hash(acc[i].salt, pass, h);
    uint8_t diff = 0;                            /* porownanie bez wczesnego wyjscia */
    for (int k = 0; k < 32; k++)
        diff |= (uint8_t)(h[k] ^ acc[i].hash[k]);
    return diff ? USER_EBADLOGIN : USER_OK;
}

const char *users_strerror(int err)
{
    switch (err) {
    case USER_OK:         return "OK";
    case USER_EEXISTS:    return "Takie konto juz istnieje";
    case USER_EBADNAME:   return "Nazwa: 1-16 znakow, litery, cyfry, _";
    case USER_EFULL:      return "Za duzo kont";
    case USER_ELASTADMIN: return "Nie mozna usunac ostatniego admina";
    case USER_ENOTFOUND:  return "Nie ma takiego konta";
    case USER_EIO:        return "Blad zapisu na dysk";
    case USER_EBADPASS:   return "Haslo: 1-24 znaki";
    case USER_EBADLOGIN:  return "Zle haslo";
    }
    return "Nieznany blad";
}

void user_login(const char *name)
{
    strcpy(current, name);
}

void user_logout(void)
{
    current[0] = 0;
}

const char *user_current(void) { return current; }

int user_is_admin(void)
{
    if (!current[0])
        return 1;
    int i = find(current);
    return i >= 0 && acc[i].u.admin;
}

void user_home(char *buf, int size)
{
    if (current[0])
        ksnprintf(buf, (size_t)size, "/home/%s", current);
    else
        ksnprintf(buf, (size_t)size, "/");
}
