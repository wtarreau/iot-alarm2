/* SPDX-License-Identifier: MIT */
/*
 * iot-alarm - the alarm clock's logic, see alarm.h. Follows esh/alarm,
 * which differs from appli.lua in these ways:
 *   - button 1's repeat does nothing on the clock (appli.lua stepped the
 *     lamp), and its press counts at the release (short) or after 1 s
 *     (long), never both
 *   - "stop" after holding button 1 on the time zone screen only redraws
 *     (appli.lua added one more hour)
 *   - the alarm time is saved (appli.lua lost it at each restart), and
 *     the settings are read again while the clock runs
 *   - the time zone screen's short press shows the board's address and
 *     the telnet password, the next one goes back to the clock; settings
 *     screens time out
 *   - the clock's colon blinks every second
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "espux_seg7.h"
#include "alarm.h"

#define MENU_TIMEOUT_MS   60000UL
#define PASSWD_TIMEOUT_MS 30000UL
#define ACK_MS            50UL

void alarm_init(struct alarm *al)
{
	memset(al, 0, sizeof(*al));
	al->low = 50;
	al->high = 100;
	al->fade_ms = 30000;
	al->stay_ms = 1800000;
	al->alarm = -600;       /* off ("-0:00") */
	al->digit = 1;
	al->dirty = 1;
}

/* floor division, the alarm's hour being negative when off */
int alarm_h(const struct alarm *al)
{
	return al->alarm >= 0 ? al->alarm / 60 : -((-al->alarm + 59) / 60);
}

int alarm_m(const struct alarm *al)
{
	return al->alarm - alarm_h(al) * 60;
}

void alarm_light_set(struct alarm *al, int state, unsigned long now)
{
	al->from = alarm_level(al, now);
	al->light = state;
	al->light_t = now;
	al->ack = 0;
}

/* from a to b at k (0-1), evenly in the square root: what the eye sees
 * of a light grows like it
 */
static float fade(float a, float b, unsigned long d, unsigned long ms)
{
	float k = ms ? (float)d / ms : 1;

	a = sqrtf(a);
	b = sqrtf(b);
	a += (b - a) * k;
	return a * a;
}

float alarm_level(struct alarm *al, unsigned long now)
{
	unsigned long d;

	/* a manual full -> fade press first acknowledges with 50 ms off,
	 * then starts the fade from the top at the end of the pulse
	 */
	if (al->ack) {
		if (now - al->ack_t < ACK_MS)
			return 0;
		al->ack = 0;
		al->light_t = al->ack_t + ACK_MS;
		al->from = al->high;
	}
	d = now - al->light_t;

	/* the next states count from the end of this one, as if the level
	 * was asked exactly then
	 */
	if (al->light == LS_SUNRISE) {
		if (d < al->fade_ms)
			return fade(al->from, al->high, d, al->fade_ms);
		al->light = LS_HIGH;
		al->light_t += al->fade_ms;
		d -= al->fade_ms;
	}
	if (al->light == LS_HIGH) {
		if (d < al->stay_ms)
			return al->high;
		al->light = LS_FADE;
		al->light_t += al->stay_ms;
		al->from = al->high;
		d -= al->stay_ms;
	}
	if (al->light == LS_FADE) {
		if (d < al->fade_ms)
			return fade(al->from, 0, d, al->fade_ms);
		al->light = LS_OFF;
		al->light_t = now;
	}
	return al->light == LS_LOW ? al->low : 0;
}

/* ---- screens ---- */

static void set_screen(struct alarm *al, int scr)
{
	al->screen = scr;
	al->dirty = 1;
}

/* back to the clock, returning the saves pending */
static int leave(struct alarm *al)
{
	int r = al->changed;

	al->changed = 0;
	set_screen(al, SCR_CLOCK);
	return r;
}

static void clock_b1(struct alarm *al, enum ux_deb_event ev, unsigned long now)
{
	int st = al->light;
	int ack;

	if (ev == UX_DEB_RELEASE)       /* off/low, or the next stage */
		st = st == LS_OFF ? LS_LOW : st == LS_LOW || st == LS_FADE ? LS_OFF : st + 1;
	else if (ev == UX_DEB_LONG)     /* sunrise, or the next stage */
		st = st < LS_SUNRISE ? LS_SUNRISE : st < LS_FADE ? st + 1 : LS_OFF;
	else
		return;
	ack = st == LS_FADE && al->light == LS_HIGH;
	alarm_light_set(al, st, now);
	if (ack) {
		al->ack = 1;
		al->ack_t = now;
	}
}

static void alarm_b1(struct alarm *al)
{
	int ah = alarm_h(al), am = alarm_m(al);

	switch (al->digit) {
	case 1:         /* tens of hours; negative: off */
		if (ah == -10)
			ah = 0;
		else if (ah < 0)
			ah = -ah;
		else
			ah += 10;
		if (ah == 30)
			ah = -10;
		else if (ah > 23)
			ah = -(ah % 10);
		break;
	case 2:
		if (ah < 0) {
			if (--ah < -10)
				ah += 10;
		} else if (++ah == 24)
			ah = 0;
		break;
	case 4:
		am += 10;
		break;
	case 5:
		am += 1;
		break;
	}
	if (am > 59)
		am -= 60;
	al->alarm = ah * 60 + am;
	al->changed |= AL_SAVE_ALARM;
}

int alarm_button(struct alarm *al, int btn, enum ux_deb_event ev, unsigned long now)
{
	int r = 0;

	/* esh's events only: short (at the release), long, repeat */
	if (ev != UX_DEB_RELEASE && ev != UX_DEB_LONG && ev != UX_DEB_REPEAT)
		return 0;
	/* repeats only step button 1's menus: elsewhere they would only
	 * redraw the screen, flickering while held
	 */
	if (ev == UX_DEB_REPEAT &&
	    (btn != 1 || (al->screen != SCR_ALARM && al->screen != SCR_TZ)))
		return 0;
	al->last_ev = now;
	switch (al->screen) {
	case SCR_CLOCK:
		if (btn == 1)
			clock_b1(al, ev, now);
		else if (ev == UX_DEB_RELEASE) {
			/* as saved now, a change over telnet included */
			al->digit = 1;
			set_screen(al, SCR_ALARM);
			r = AL_LOAD_ALARM;
		} else if (ev == UX_DEB_LONG)
			set_screen(al, SCR_TZ);
		break;
	case SCR_ALARM:
		if (btn == 1)
			alarm_b1(al);
		else if (ev == UX_DEB_RELEASE)
			al->digit = al->digit <= 1 ? 5 : al->digit == 4 ? 2 : al->digit - 1;
		else if (ev == UX_DEB_LONG)
			r = leave(al);
		break;
	case SCR_TZ:
		if (btn == 1) {
			if (++al->tz_hours > 14)
				al->tz_hours = -12;
			/* applied at once, saved when leaving */
			al->changed |= AL_SAVE_TZ;
			r = AL_SET_TZ;
		} else if (ev == UX_DEB_RELEASE) {
			set_screen(al, SCR_PASSWD);
			r = AL_LOAD_PW;
		} else if (ev == UX_DEB_LONG)
			r = leave(al);
		break;
	case SCR_PASSWD:
		if (btn == 2 && ev == UX_DEB_RELEASE)
			r = leave(al);
		break;
	}
	al->dirty = 1;
	return r;
}

int alarm_tick(struct alarm *al, int wd, int h, int m, int s, unsigned long now)
{
	unsigned long idle = now - al->last_ev;
	int r = 0;

	if (s != al->s && al->screen == SCR_CLOCK) {
		/* the colon alone when nothing else changed */
		if (wd == al->wd && h == al->h && m == al->m && !al->dirty)
			al->dirty = 2;
		else
			al->dirty = 1;
		/* what a telnet session may have changed: settings while
		 * on the clock only, menus' edits must stay
		 */
		r = s == 0 ? AL_LOAD_ALL : AL_LOAD_TZ;
	}
	al->wd = wd;
	al->h = h;
	al->m = m;
	al->s = s;
	/* appli.lua: only from off, during the first 2 s of the minute */
	if (wd && h == alarm_h(al) && m == alarm_m(al) && s < 2) {
		if (!al->fired && al->light == LS_OFF)
			alarm_light_set(al, LS_SUNRISE, now);
		al->fired = 1;
	} else
		al->fired = 0;
	if ((al->screen == SCR_PASSWD && idle >= PASSWD_TIMEOUT_MS) ||
	    (al->screen != SCR_CLOCK && idle >= MENU_TIMEOUT_MS))
		r |= leave(al);
	return r;
}

int alarm_draw(struct alarm *al, struct ux_fb *f, int force)
{
	struct ux_seg7_dim d;
	char buf[24];
	const char *p;
	int ah, ul = -1;

	if (!al->dirty && !force)
		return 0;
	if (al->dirty == 2 && !force && al->screen == SCR_CLOCK) {
		/* its cell alone: less to send, no flicker */
		al->dirty = 0;
		ux_seg7_dim(1, &d);
		ux_seg7_char(f, 5 * d.adv, 0, al->s & 1 ? ' ' : ':', 1, 1, 0, 0);
		return 1;
	}
	al->dirty = 0;
	ux_gfx_boxf(f, 0, 0, f->w - 1, f->h - 1, 0);
	switch (al->screen) {
	case SCR_CLOCK:
		if (!al->wd)    /* clock not set yet */
			snprintf(buf, sizeof(buf), "   --%c--", al->s & 1 ? ' ' : ':');
		else
			snprintf(buf, sizeof(buf), "%d  %02d%c%02d", al->wd, al->h,
			         al->s & 1 ? ' ' : ':', al->m);
		break;
	case SCR_ALARM:
		ah = alarm_h(al);
		if (ah < 0)
			snprintf(buf, sizeof(buf), "-%d:%02d", (10 - ah) % 10, alarm_m(al));
		else
			snprintf(buf, sizeof(buf), "%02d:%02d", ah, alarm_m(al));
		ul = al->digit - 1;
		break;
	case SCR_TZ:
		snprintf(buf, sizeof(buf), "%02d", al->tz_hours);
		break;
	case SCR_PASSWD:
		/* the address to telnet to, then the password: in 8x8 on two
		 * lines when longer than one of 8x16
		 */
		p = al->ip ? al->ip : "no Wi-Fi";
		ux_gfx_text(f, 0, 0, p, strnlen(p, 16), 0, 16, 1, 1, 0);
		p = al->passwd && *al->passwd ? al->passwd : "-";
		if (strlen(p) <= 16)
			ux_gfx_text(f, 0, 16, p, strlen(p), 0, 16, 1, 1, 0);
		else {
			ux_gfx_text(f, 0, 16, p, 16, 0, 8, 1, 1, 0);
			ux_gfx_text(f, 0, 24, p + 16, strnlen(p + 16, 16), 0, 8, 1, 1, 0);
		}
		return 1;
	}
	ux_seg7_str(f, 0, 0, buf, 1, 1, -1, ul);
	return 1;
}
