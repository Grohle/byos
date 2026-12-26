/* topbar_batt.h - is the battery of the R3 II's status bar (theme/topbar.py) in the picture? By its outline. The
 * shell (has_statusbar) and the display library (sb_fix) count bright pixels where the battery is, and that is
 * the fill, that HiBy cuts to 27 px x the charge from the left: below 32 %, off the charger, nothing bright is
 * left there (the outline is grey, red at the end), so the bar "was not there": no "%", the clock of the apps
 * stopped, HiBy's pages not recognised. The outline is there at any charge: on its four sides, a line lighter
 * than what is just outside it. tests/topbar_test.c: every charge, with the theme's own pictures. */
#ifndef TOPBAR_BATT_H
#define TOPBAR_BATT_H
#include <stdint.h>
#include "topbar_layout.h"
static inline int topbar_lv(uint16_t p)          /* the brightest of the three colours, 0-63 */
{
    int r = p >> 11 << 1, g = p >> 5 & 63, b = (p & 31) << 1;
    return r > g ? (r > b ? r : b) : g > b ? g : b;
}
static int topbar_battery(const uint16_t *p, int pitch)      /* pitch: pixels from one row to the next */
{
    enum { X = TOPBAR_BATT_X, Y = TOPBAR_Y0, MORE = 8 };
#define TB(x, y) topbar_lv(p[(y) * pitch + (x)])
    for (int x = X + 6; x <= X + 18; x += 2)
        if (TB(x, Y + 4) - TB(x, Y + 2) < MORE || TB(x, Y + 15) - TB(x, Y + 17) < MORE) return 0;
    for (int y = Y + 8; y <= Y + 11; y++)
        if (TB(X + 1, y) - TB(X - 2, y) < MORE || TB(X + 23, y) - TB(X + 29, y) < MORE) return 0;
#undef TB
    return 1;
}
#endif
