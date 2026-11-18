/* Halim Jarrar, 2026. GPL-3.0-or-later. Card speed test (GBV_SPEEDTEST builds). */
#ifndef GBV_SPEEDTEST_H
#define GBV_SPEEDTEST_H
/* A file plays without late pictures when the card's 16-sector speed is at
 * least this many tenths times its peak rate (emulator calibration, see
 * speedtest.c). */
#ifndef SPEED_FACTOR_X10
#define SPEED_FACTOR_X10 25u
#endif
void speedtest_run(const char *cart);
#endif
