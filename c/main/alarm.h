/* SPDX-License-Identifier: MIT */
/*
 * iot-alarm - the alarm clock's logic, behaving as esh/alarm (option B,
 * the one in use), itself ported from iot-alarm's appli.lua. Portable:
 * no ESP header, no task, no pin access. The glue (app.c on the
 * ESP8266, test/test_alarm.c on Unix) feeds it button events, the local
 * time, the settings it asks to read, and applies the lamp's duty and
 * the screen drawn into a framebuffer of espux_gfx.h.
 *
 * Buttons: events of espux_debounce.h, used as esh's "button" reports
 * them: release = short (a short press, at its release), long (held
 * 1 s), repeat (every 200 ms after); press and stop are ignored.
 *
 *   screen    button 1                      button 2
 *   --------  ----------------------------  -----------------------------
 *   clock     short: lamp off/low/next      short: alarm setting
 *             long: sunrise / next state    long: time zone setting
 *   alarm     +1 on the underlined digit    short: next digit (<-)
 *             (hold to repeat)              long: save, back to clock
 *   timezone  +1 hour, -12..+14 (repeats)   short: telnet password
 *                                           long: save, back to clock
 *   password  -                             short: back to clock
 *   (the board's address, then the telnet password)
 *
 * A short or long press from full to fading first gives a 50 ms off
 * pulse, then restarts the fade from full; automatic fading does not.
 *
 * Every setting screen goes back to the clock after a while without any
 * press (the password one sooner), saving what was changed.
 */
#ifndef ALARM_H
#define ALARM_H

#include "espux_gfx.h"
#include "espux_debounce.h"

/* lamp states: off, low, sunrise (fading up to high), high (for stay_ms),
 * fading out (to 0), as esh/alarm's LS
 */
enum { LS_OFF, LS_LOW, LS_SUNRISE, LS_HIGH, LS_FADE };

/* screens */
enum { SCR_CLOCK, SCR_ALARM, SCR_TZ, SCR_PASSWD };

/* what the glue must do after a call: bits */
#define AL_SAVE_ALARM 0x01      /* keep al->alarm (leaving the menu) */
#define AL_SAVE_TZ    0x02      /* keep the time zone (leaving the menu) */
#define AL_SET_TZ     0x04      /* the menu changed al->tz_hours: the time
                                 * zone becomes that plain offset now
                                 */
#define AL_LOAD_TZ    0x08      /* read the time zone setting again */
#define AL_LOAD_ALL   0x10      /* read every setting again */
#define AL_LOAD_ALARM 0x20      /* read the alarm setting again */
#define AL_LOAD_PW    0x40      /* read the telnet password into passwd,
                                 * the board's address into ip
                                 */

struct alarm {
	/* settings (alarm_init()'s defaults, then the glue's) */
	float low, high;        /* duty %, button 1's level, the top (50, 100) */
	unsigned long fade_ms;  /* sunrise and fade out (30 s) */
	unsigned long stay_ms;  /* at the top between them (30 min) */
	int alarm;              /* minutes after midnight, local; < 0: off,
	                         * the ones of the hour kept: -h*60+m (h 1-9),
	                         * hour 0 as -10 (-600: 0:00 off)
	                         */
	int tz_hours;           /* hours east of UTC now, -12..14: the glue
	                         * sets it at each tick
	                         */
	const char *passwd;     /* shown by the password screen, or NULL */
	const char *ip;         /* above it, or NULL: no Wi-Fi */

	/* state */
	int light;              /* LS_* */
	unsigned long light_t;  /* when it changed (ms) */
	float from;             /* the duty then, where a fade starts */
	int ack;                /* a manual full -> fade press: off pulse */
	unsigned long ack_t;    /* when that pulse started (ms) */
	int screen, digit;      /* digit: 1, 2, 4, 5 in "HH:MM" */
	int dirty;              /* 1: the screen must be drawn again,
	                         * 2: only the clock's colon changed
	                         */
	int changed;            /* AL_SAVE_* pending for when leaving */
	unsigned long last_ev;  /* last button event (ms), for timeouts */
	int wd, h, m, s;        /* local time last given (wd 1-7, Sun=1) */
	int fired;              /* the alarm started this minute */
};

void alarm_init(struct alarm *al);

/* the alarm's hour (< 0: off) and minute */
int alarm_h(const struct alarm *al);
int alarm_m(const struct alarm *al);

/* the lamp to state at now (also the "light" command); fades start from
 * the duty reached
 */
void alarm_light_set(struct alarm *al, int state, unsigned long now);

/* button btn (1 or 2) gave event ev at now; returns AL_* bits */
int alarm_button(struct alarm *al, int btn, enum ux_deb_event ev, unsigned long now);

/* the local time is wd (1-7, Sunday 1) h:m:s at now (ms), wd 0 when the
 * clock is not set yet; starts the sunrise at the alarm's time, leaves
 * the setting screens after a while, and on the clock screen asks for
 * the time zone at each second, every setting at second 0. Returns AL_*
 * bits.
 */
int alarm_tick(struct alarm *al, int wd, int h, int m, int s, unsigned long now);

/* the lamp's duty in %, at now (moves through the sunrise states); the
 * fades go evenly in the square root of the duty, as esh's "pwm fade -q"
 */
float alarm_level(struct alarm *al, unsigned long now);

/* the current screen drawn in f, when al->dirty or always if force
 * (then in full); returns 1 if something was drawn
 */
int alarm_draw(struct alarm *al, struct ux_fb *f, int force);

#endif
