#ifndef USERS_H
#define USERS_H

/* Konta uzytkownikow. Zapisane w pliku /etc/users, jedna linia na konto:
 *   nazwa:rola:sol(hex):hash(hex)       rola: a = admin, u = zwykly
 * Haslo nie jest przechowywane - tylko jego "odcisk": SHA-256 z losowa sola,
 * liczony wielokrotnie (zeby zgadywanie hasel bylo wolne). */

#define USER_NAME_MAX 16
#define USER_PASS_MAX 24
#define USER_MAX      8

enum {
    USER_OK = 0,
    USER_EEXISTS    = -1,   /* takie konto juz jest */
    USER_EBADNAME   = -2,   /* nazwa: 1-16 znakow, litery, cyfry, _ */
    USER_EFULL      = -3,   /* za duzo kont */
    USER_ELASTADMIN = -4,   /* nie mozna usunac ostatniego admina */
    USER_ENOTFOUND  = -5,
    USER_EIO        = -6,   /* nie udalo sie zapisac na dysk */
    USER_EBADPASS   = -7,   /* puste lub za dlugie haslo */
    USER_EBADLOGIN  = -8,   /* zle haslo */
};

struct user {
    char name[USER_NAME_MAX + 1];
    int admin;
};

void users_load(void);                     /* wczytuje /etc/users (po starcie dysku) */
int  users_count(void);
const struct user *users_get(int i);
int  users_name_ok(const char *name);
int  users_add(const char *name, const char *pass, int admin);   /* tworzy tez /home/<nazwa> */
int  users_remove(const char *name);       /* folder domowy zostaje */
int  users_set_password(const char *name, const char *pass);
int  users_check(const char *name, const char *pass);            /* USER_OK = haslo dobre */
const char *users_strerror(int err);

/* Zalogowany uzytkownik ("" = nikt, np. tryb tekstowy) */
void user_login(const char *name);
void user_logout(void);
const char *user_current(void);
int  user_is_admin(void);                  /* nikt nie zalogowany = tak (konsola awaryjna) */
void user_home(char *buf, int size);       /* "/home/nazwa" albo "/" */

#endif
