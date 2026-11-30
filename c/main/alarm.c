/* SPDX-License-Identifier: MIT */
/*
 * iot-alarm - the alarm clock's logic, see alarm.h. Follows appli.lua,
 * with these differences (esh/alarm's too):
 *   - button 1's repeat does nothing on the clock (appli.lua stepped the
 *     lamp), and its press counts at the release (short) or after 1 s
 *     (long), never both
 *   - "stop" after holding button 1 on the time zone screen only redraws
 *     (appli.lua added one more hour)
 *   - the ramp down uses stop_ms (appli.lua defined LIGHT_STOP_TIME but
 *     used LIGHT_FULL_TIME; both are 30 s)
 *   - the alarm time is saved (appli.lua lost it at each restart)
 *   - the time zone screen's short press shows the telnet password, the
 *     next one goes back to the clock; settings screens time out
 *   - the clock's colon blinks every second
 */
#include <stdio.h>
#include <string.h>
#include "espux_seg7.h"
#include "alarm.h"

#define MENU_TIMEOUT_MS   60000UL
#define PASSWD_TIMEOUT_MS 30000UL

void alarm_init(struct alarm *al)
{
	memset(al, 0, sizeof(*al));
	al->full_ms = 30000;
	al->stay_ms = 1800000;
	al->stop_ms = 30000;
	al->faint = 160;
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
	al->light = state;
	al->light_t = now;
}

/* ms spent in the current light state, 0 when idle */
static unsigned long light_dur(const struct alarm *al, unsigned long now)
{
	return al->light == LS_IDLE ? 0 : now - al->light_t;
}

int alarm_level(struct alarm *al, unsigned long now)
{
	unsigned long d = light_dur(al, now);

	if (al->light == LS_FULL_START) {
		if (d < al->full_ms)
			return (int)((unsigned long long)d * 1023 / al->full_ms);
		/* the next states count from the end of this one, as if the
		 * level was asked exactly then (appli.lua counted from the
		 * call, a 100 ms tick later at most)
		 */
		alarm_light_set(al, LS_FULL, al->light_t + al->full_ms);
		d = light_dur(al, now);
	}
	if (al->light == LS_FULL) {
		if (d < al->stay_ms)
			return 1023;
		alarm_light_set(al, LS_FULL_STOP, al->light_t + al->stay_ms);
		d = light_dur(al, now);
	}
	if (al->light == LS_FULL_STOP) {
		if (d < al->stop_ms)
			return 1023 - (int)((unsigned long long)d * 1023 / al->stop_ms);
		alarm_light_set(al, LS_IDLE, now);
	}
	if (al->light == LS_FAINT)
		return al->faint;
	return 0;
}

float alarm_duty(int level)
{
	if (level < 0)
		level = 0;
	if (level > 1023)
		level = 1023;
	return (float)level * level / (1023.0f * 1023.0f) * 100.0f;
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

	if (ev == UX_DEB_RELEASE) {
		/* off/faint, or the next sunrise state */
		if (st == LS_IDLE)
			st = LS_FAINT;
		else if (st == LS_FAINT)
			st = LS_IDLE;
		else if (st < LS_FULL_STOP)
			st++;
		else
			st = LS_IDLE;
	} else if (ev == UX_DEB_LONG) {
		/* sunrise, or the next state */
		if (st < LS_FULL_START)
			st = LS_FULL_START;
		else if (st < LS_FULL_STOP)
			st++;
		else
			st = LS_IDLE;
	} else
		return;
	alarm_light_set(al, st, now);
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
	al->last_ev = now;
	switch (al->screen) {
	case SCR_CLOCK:
		if (btn == 1)
			clock_b1(al, ev, now);
		else if (ev == UX_DEB_RELEASE) {
			al->digit = 1;
			set_screen(al, SCR_ALARM);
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
			/* the glue applies it at once, like appli.lua;
			 * saved when leaving
			 */
			al->changed |= AL_SAVE_TZ;
		} else if (ev == UX_DEB_RELEASE)
			set_screen(al, SCR_PASSWD);
		else if (ev == UX_DEB_LONG)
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

	if (wd != al->wd || h != al->h || m != al->m || (s ^ al->s) & 1)
		if (al->screen == SCR_CLOCK)
			al->dirty = 1;
	al->wd = wd;
	al->h = h;
	al->m = m;
	al->s = s;
	/* appli.lua: only from idle, during the first 2 s of the minute */
	if (wd && h == alarm_h(al) && m == alarm_m(al) && s < 2) {
		if (!al->fired && al->light == LS_IDLE)
			alarm_light_set(al, LS_FULL_START, now);
		al->fired = 1;
	} else
		al->fired = 0;
	if (al->screen == SCR_PASSWD && idle >= PASSWD_TIMEOUT_MS)
		return leave(al);
	if (al->screen != SCR_CLOCK && idle >= MENU_TIMEOUT_MS)
		return leave(al);
	return 0;
}

int alarm_draw(struct alarm *al, struct ux_fb *f, int force)
{
	char buf[24];
	int ah, ul = -1;

	if (!al->dirty && !force)
		return 0;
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
		snprintf(buf, sizeof(buf), "%.9s", al->passwd ? al->passwd : "--------");
		break;
	}
	ux_seg7_str(f, 0, 0, buf, 1, 1, -1, ul);
	return 1;
}

int alarm_seg7_safe(const char *s)
{
	for (; *s; s++)
		if (!strchr(ALARM_PW_SET, *s))
			return 0;
	return 1;
}
