#ifndef ICONS_H
#define ICONS_H

/* Ikony NaszOS rysowane w kodzie (src/icons.c) - zadnych plikow graficznych.
 * Rozmiary: 16, 24, 32 albo 48 pikseli. */

enum {
    ICON_NONE, ICON_TERMINAL, ICON_BROWSER, ICON_FILES, ICON_SNAKE, ICON_PIANO, ICON_CALENDAR,
    ICON_SETTINGS, ICON_ACCOUNTS, ICON_ABOUT, ICON_TEXT_MODE, ICON_LOGOUT, ICON_REBOOT, ICON_SHUTDOWN,
    ICON_PAGE, ICON_PROGRAM, ICON_TOTAL
};

void icon_draw(int icon, int x, int y, int size);

#endif
