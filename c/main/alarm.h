/* SPDX-License-Identifier: MIT */
/*
 * iot-alarm - the alarm clock's logic, ported from iot-alarm's appli.lua.
 * Portable: no ESP header, no task, no pin access. The glue (app.c on the
 * ESP8266, test/test_alarm.c on Unix) feeds it button events, the time
 * and the local time of day, and applies what it asks: the lamp's level
 * and a redraw of the screen into a framebuffer of espux_gfx.h.
 *
 * Buttons: events of espux_debounce.h, used as esh's "button" reports
 * them: release = short (a short press, at its release), long (held
 * 1 s), repeat (every 200 ms after); press and stop are ignored.
 *
 *   screen    button 1                      button 2
 *   --------  ----------------------------  -----------------------------
 *   clock     short: lamp off/faint/next    short: alarm setting
 *             long: sunrise / next state    long: time zone setting
 *   alarm     +1 on the underlined digit    short: next digit (<-)
 *             (hold to repeat)              long: save, back to clock
 *   timezone  +1 hour, -12..+14 (repeats)   short: telnet password
 *                                           long: save, back to clock
 *   password  -                             short: back to clock
 *
 * Every setting screen goes back to the clock after a while without any
 * press (the password one sooner), saving what was changed.
 */
#ifndef ALARM_H
#define ALARM_H

#include "espux_gfx.h"
#include "espux_debounce.h"

/* light states, as in appli.lua */
enum { LS_IDLE, LS_FAINT, LS_FULL_START, LS_FULL, LS_FULL_STOP };

/* screens */
enum { SCR_CLOCK, SCR_ALARM, SCR_TZ, SCR_PASSWD };

/* what the glue must do after a call: bits */
#define AL_SAVE_ALARM 1         /* al->alarm changed: keep it */
#define AL_SAVE_TZ    2         /* al->tz_hours changed: keep it (the glue
                                 * applies tz_hours as soon as it changes)
                                 */

struct alarm {
	/* settings (defaults from alarm_init(), may be changed) */
	unsigned long full_ms;  /* sunrise ramp up (30 s) */
	unsigned long stay_ms;  /* then full light (30 min) */
	unsigned long stop_ms;  /* then ramp down (30 s) */
	int faint;              /* level of a short press, 0-1023 (160) */
	int alarm;              /* minutes of the day; hour -10..-1: off,
	                         * other digits kept (see appli.lua)
	                         */
	int tz_hours;           /* -12..14 */
	const char *passwd;     /* shown by the password screen, or NULL */

	/* state */
	int light;              /* LS_* */
	unsigned long light_t;  /* when it changed (ms) */
	int screen, digit;      /* digit: 1, 2, 4, 5 in "HH:MM" */
	int dirty;              /* the screen must be drawn again */
	int changed;            /* AL_SAVE_* pending for when leaving */
	unsigned long last_ev;  /* last button event (ms), for timeouts */
	int wd, h, m, s;        /* local time last given (wd 1-7, Sun=1) */
	int fired;              /* the alarm started this minute */
};

void alarm_init(struct alarm *al);

/* the alarm's hour (< 0: off) and minute */
int alarm_h(const struct alarm *al);
int alarm_m(const struct alarm *al);

/* light state changed by hand (the "light" command), at now */
void alarm_light_set(struct alarm *al, int state, unsigned long now);

/* button btn (1 or 2) gave event ev at now; returns AL_SAVE_* bits */
int alarm_button(struct alarm *al, int btn, enum ux_deb_event ev, unsigned long now);

/* the local time is wd (1-7, Sunday 1) h:m:s at now (ms), wd 0 when the
 * clock is not set yet; starts the sunrise at the alarm's time, leaves
 * the setting screens after a while. Returns AL_SAVE_* bits.
 */
int alarm_tick(struct alarm *al, int wd, int h, int m, int s, unsigned long now);

/* the lamp's level, 0-1023, at now (moves through the sunrise states) */
int alarm_level(struct alarm *al, unsigned long now);

/* the PWM duty in % for a level, on a quadratic curve as appli.lua */
float alarm_duty(int level);

/* the current screen drawn in f (cleared first), when al->dirty or
 * always if force; returns 1 if something was drawn
 */
int alarm_draw(struct alarm *al, struct ux_fb *f, int force);

/* 1 if every character of s can be shown in 7 segments, without two of
 * them looking alike (g/9, s/5); the password alphabet below is
 */
int alarm_seg7_safe(const char *s);
#define ALARM_PW_SET "abcdefhijnpqrtuy234678"

#endif
