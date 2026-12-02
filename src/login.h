#ifndef LOGIN_H
#define LOGIN_H

/* Ekran logowania na calym ekranie (albo kreator pierwszego konta, gdy nie
 * ma zadnych kont). Wraca dopiero po zalogowaniu - wtedy user_current()
 * zwraca nazwe uzytkownika. Wymaga wlaczonej grafiki (gfx_begin). */
void login_run(void);

#endif
