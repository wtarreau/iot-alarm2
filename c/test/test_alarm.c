/* SPDX-License-Identifier: MIT */
/*
 * Host test of the alarm clock's logic (../main/alarm.c): button
 * sequences, the sunrise curve, the alarm firing, timeouts, the settings
 * asked again, and each
 * screen drawn to a PNG file (128x32, as the OLED shows it).
 *
 *   make -C c/test        # builds and runs, writes the screens to c/test/out/
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "espux_png.h"
#include "alarm.h"

static int fails, checks;

#define CHECK(cond, ...) do {                                           \
	checks++;                                                       \
	if (!(cond)) {                                                  \
		fails++;                                                \
		printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond);  \
		printf(__VA_ARGS__);                                    \
		printf("\n");                                           \
	}                                                               \
} while (0)

static uint8_t px[128 * 32 / 8];
static uint32_t pal[2] = { 0x000000, 0xffffff };
static struct ux_fb fb;

static void png(struct alarm *al, const char *name)
{
	char path[64];
	int fd;

	alarm_draw(al, &fb, 1);
	snprintf(path, sizeof(path), "out/%s.png", name);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0 || ux_png_write_fd(fd, px, 128, 32, 128, 1, pal) != UX_OK)
		printf("cannot write %s\n", path);
	if (fd >= 0)
		close(fd);
}

/* a short press: press then release (esh's "short") */
static int click(struct alarm *al, int btn, unsigned long t)
{
	return alarm_button(al, btn, UX_DEB_PRESS, t) |
	       alarm_button(al, btn, UX_DEB_RELEASE, t + 100);
}

/* held: press, long, n repeats, stop */
static int hold(struct alarm *al, int btn, int n, unsigned long t)
{
	int r = alarm_button(al, btn, UX_DEB_PRESS, t);

	r |= alarm_button(al, btn, UX_DEB_LONG, t + 1000);
	for (int i = 0; i < n; i++)
		r |= alarm_button(al, btn, UX_DEB_REPEAT, t + 1200 + 200 * i);
	return r | alarm_button(al, btn, UX_DEB_STOP, t + 1300 + 200 * n);
}

static int near(float a, float b)
{
	return a - b < 0.01f && b - a < 0.01f;
}

static void test_light(void)
{
	struct alarm al;
	unsigned long t = 1000;

	alarm_init(&al);
	CHECK(alarm_level(&al, t) == 0, "off");
	click(&al, 1, t);
	CHECK(al.light == LS_LOW && alarm_level(&al, t) == 50, "low %d", al.light);
	al.low = 30;    /* changed in kv: applied at once */
	CHECK(alarm_level(&al, t) == 30, "low changed");
	click(&al, 1, t + 500);
	CHECK(al.light == LS_OFF, "off again %d", al.light);

	/* long press from off: the press alone does nothing, long -> sunrise */
	t = 10000;
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	CHECK(al.light == LS_OFF, "press alone %d", al.light);
	alarm_button(&al, 1, UX_DEB_LONG, t + 1000);
	alarm_button(&al, 1, UX_DEB_REPEAT, t + 1200);
	alarm_button(&al, 1, UX_DEB_STOP, t + 1300);
	CHECK(al.light == LS_SUNRISE, "sunrise, repeat ignored %d", al.light);
	t += 1000;
	/* evenly in the square root: half way, a quarter of the duty */
	CHECK(near(alarm_level(&al, t + 15000), 25), "half way %f", alarm_level(&al, t + 15000));
	CHECK(alarm_level(&al, t + 30000) == 100 && al.light == LS_HIGH, "high");
	CHECK(alarm_level(&al, t + 30000 + 1799999) == 100, "still high");
	CHECK(near(alarm_level(&al, t + 30000 + 1800000 + 15000), 25) && !al.ack,
	      "automatic fade out has no acknowledgement %f",
	      alarm_level(&al, t + 30000 + 1800000 + 15000));
	CHECK(alarm_level(&al, t + 30000 + 1800000 + 30000) == 0 && al.light == LS_OFF, "done");

	/* a level asked late jumps straight through the states */
	alarm_light_set(&al, LS_SUNRISE, 0);
	CHECK(alarm_level(&al, 3600000) == 0 && al.light == LS_OFF, "late %d", al.light);

	/* from low, the sunrise starts at low's level; button 1 then steps
	 * through the stages: high, fading out from it, off
	 */
	al.low = 49;
	t = 4000000;
	click(&al, 1, t);
	hold(&al, 1, 0, t + 1000);
	CHECK(al.light == LS_SUNRISE && near(alarm_level(&al, t + 2000), 49), "from low %f",
	      alarm_level(&al, t + 2000));
	CHECK(near(alarm_level(&al, t + 2000 + 15000), 72.25), "half from low %f",
	      alarm_level(&al, t + 2000 + 15000));
	click(&al, 1, t + 20000);
	CHECK(al.light == LS_HIGH && alarm_level(&al, t + 20200) == 100, "cut to high");
	click(&al, 1, t + 30000);
	CHECK(al.light == LS_FADE && al.ack && alarm_level(&al, t + 30100) == 0,
	      "full -> fade acknowledgement off");
	CHECK(alarm_level(&al, t + 30149) == 0, "acknowledgement pulse lasts 50 ms");
	CHECK(near(alarm_level(&al, t + 30150), 100) && !al.ack,
	      "fade restarts from full after pulse");
	CHECK(alarm_level(&al, t + 31000) < 100, "fading");
	click(&al, 1, t + 40000);
	CHECK(al.light == LS_OFF && alarm_level(&al, t + 40100) == 0, "cut off");

	/* the settings' times */
	al.fade_ms = 1000;
	al.stay_ms = 2000;
	alarm_light_set(&al, LS_SUNRISE, 0);
	CHECK(alarm_level(&al, 1000) == 100 && alarm_level(&al, 2999) == 100, "short stay");
	CHECK(alarm_level(&al, 3500) < 100 && alarm_level(&al, 4000) == 0, "short fade");
}

static void test_alarm_edit(void)
{
	struct alarm al;
	unsigned long t = 1000;
	int r;

	alarm_init(&al);
	r = click(&al, 2, t);
	CHECK(al.screen == SCR_ALARM && al.digit == 1 && r == AL_LOAD_ALARM, "alarm screen %d", r);
	png(&al, "alarm-off");

	/* tens of hours from "off" (-10): 0, 10, 20, then off again */
	click(&al, 1, t);
	CHECK(alarm_h(&al) == 0, "h %d", alarm_h(&al));
	click(&al, 1, t);
	click(&al, 1, t);
	CHECK(alarm_h(&al) == 20, "h %d", alarm_h(&al));
	click(&al, 1, t);
	CHECK(alarm_h(&al) == -10, "h %d", alarm_h(&al));
	click(&al, 1, t);       /* 00:00 */

	/* digits right to left: 5, 4, 2, 1 */
	click(&al, 2, t);
	CHECK(al.digit == 5, "digit %d", al.digit);
	click(&al, 2, t);
	CHECK(al.digit == 4, "digit %d", al.digit);
	click(&al, 1, t);       /* 3 x 10 min */
	click(&al, 1, t);
	click(&al, 1, t);
	click(&al, 2, t);
	CHECK(al.digit == 2, "digit %d", al.digit);
	hold(&al, 1, 6, t);     /* long and 6 repeats: +7 */
	CHECK(alarm_h(&al) == 7 && alarm_m(&al) == 30, "07:30 %d:%d", alarm_h(&al), alarm_m(&al));
	png(&al, "alarm-0730");

	/* 15 then 25 > 23: off with the ones digit kept, shown "-5" */
	al.alarm = 5 * 60 + 30;
	al.digit = 1;
	click(&al, 1, t);
	click(&al, 1, t);
	CHECK(alarm_h(&al) == -5 && alarm_m(&al) == 30, "off %d:%d", alarm_h(&al), alarm_m(&al));
	png(&al, "alarm-off-0530");
	click(&al, 1, t);
	CHECK(alarm_h(&al) == 5, "on again %d", alarm_h(&al));

	/* ones of hours while off: -9 -> -10 -> -1 */
	al.alarm = -9 * 60;
	al.digit = 2;
	click(&al, 1, t);
	CHECK(alarm_h(&al) == -10, "%d", alarm_h(&al));
	click(&al, 1, t);
	CHECK(alarm_h(&al) == -1, "%d", alarm_h(&al));

	al.alarm = 7 * 60 + 30;
	r = hold(&al, 2, 0, t);
	CHECK(al.screen == SCR_CLOCK && r == AL_SAVE_ALARM, "saved, back %d %d", al.screen, r);
}

static void test_fire(void)
{
	struct alarm al;

	alarm_init(&al);
	al.alarm = 7 * 60 + 30;
	alarm_tick(&al, 2, 7, 29, 59, 1000);
	CHECK(al.light == LS_OFF, "not yet");
	alarm_tick(&al, 2, 7, 30, 0, 2000);
	CHECK(al.light == LS_SUNRISE, "fired %d", al.light);
	/* switched off at once: not started again in the same 2 s */
	alarm_light_set(&al, LS_OFF, 2200);
	alarm_tick(&al, 2, 7, 30, 1, 3000);
	CHECK(al.light == LS_OFF, "not again %d", al.light);
	/* nor while lit: the low light stays */
	alarm_light_set(&al, LS_LOW, 4000);
	alarm_tick(&al, 2, 7, 31, 0, 4100);
	alarm_tick(&al, 3, 7, 30, 0, 4200);
	CHECK(al.light == LS_LOW, "lit %d", al.light);
	alarm_light_set(&al, LS_OFF, 4300);
	/* nor before the clock is set */
	al.alarm = 0;
	alarm_tick(&al, 0, 0, 0, 0, 5000);
	CHECK(al.light == LS_OFF, "no clock");
	/* off: never */
	al.alarm = -10 * 60;
	for (int h = 0; h < 24; h++)
		alarm_tick(&al, 1, h, 0, 0, 6000 + h);
	CHECK(al.light == LS_OFF, "off");
}

/* the settings read again, the screen's updates */
static void test_reload(void)
{
	struct alarm al;
	int r;

	alarm_init(&al);
	alarm_tick(&al, 2, 7, 29, 58, 1000);
	al.dirty = 0;
	r = alarm_tick(&al, 2, 7, 29, 59, 2000);
	CHECK(r == AL_LOAD_TZ && al.dirty == 2, "next second: tz, colon %d %d", r, al.dirty);
	r = alarm_tick(&al, 2, 7, 29, 59, 2100);
	CHECK(r == 0, "same second %d", r);
	al.dirty = 0;
	r = alarm_tick(&al, 2, 7, 30, 0, 3000);
	CHECK(r == AL_LOAD_ALL && al.dirty == 1, "second 0: all, full redraw %d %d", r, al.dirty);
	/* the colon's cell alone gives the same screen as a full redraw */
	{
		uint8_t full[sizeof(px)];

		alarm_draw(&al, &fb, 1);
		alarm_tick(&al, 2, 7, 30, 1, 3050);
		CHECK(al.dirty == 2 && alarm_draw(&al, &fb, 0), "colon drawn");
		memcpy(full, px, sizeof(px));
		alarm_draw(&al, &fb, 1);
		CHECK(!memcmp(full, px, sizeof(px)), "colon cell = full redraw");
	}
	hold(&al, 2, 0, 3100);
	r = alarm_tick(&al, 2, 7, 30, 2, 5000);
	r |= alarm_tick(&al, 2, 7, 31, 0, 60000);
	CHECK(al.screen == SCR_TZ && r == 0, "none in a menu %d", r);

	/* repeats where they do nothing: no redraw (no flicker while held) */
	hold(&al, 2, 0, 6000);
	al.dirty = 0;
	alarm_button(&al, 2, UX_DEB_REPEAT, 7200);
	alarm_button(&al, 1, UX_DEB_REPEAT, 7400);
	CHECK(al.screen == SCR_CLOCK && !al.dirty, "repeats ignored on the clock %d", al.dirty);
	alarm_button(&al, 1, UX_DEB_LONG, 8000);
	al.dirty = 0;
	alarm_button(&al, 1, UX_DEB_REPEAT, 8200);
	CHECK(al.light == LS_SUNRISE && !al.dirty, "button 1 held: sunrise, then nothing");
}

static void test_tz_passwd(void)
{
	struct alarm al;
	unsigned long t = 1000;
	int r;

	alarm_init(&al);
	al.tz_hours = 1;
	al.wd = 3; al.h = 6; al.m = 45;
	png(&al, "clock");
	al.s = 1;
	png(&al, "clock-blink");

	hold(&al, 2, 0, t);
	CHECK(al.screen == SCR_TZ, "tz screen %d", al.screen);
	png(&al, "tz-1");
	r = click(&al, 1, t);
	CHECK(al.tz_hours == 2 && r == AL_SET_TZ, "tz %d %d", al.tz_hours, r);
	hold(&al, 1, 2, t);     /* long, 2 repeats; press and stop add nothing */
	CHECK(al.tz_hours == 5, "tz %d", al.tz_hours);
	al.tz_hours = 14;
	click(&al, 1, t);
	CHECK(al.tz_hours == -12, "wraps %d", al.tz_hours);
	png(&al, "tz-minus12");

	/* short -> password, short -> clock */
	r = click(&al, 2, t);
	CHECK(al.screen == SCR_PASSWD && r == AL_LOAD_PW, "password %d %d", al.screen, r);
	al.passwd = "ab3dfh7y";
	al.ip = "192.168.1.42";
	png(&al, "passwd");
	al.passwd = "Secret-Pass-0123456789";       /* 8x8 on two lines */
	al.ip = NULL;
	png(&al, "passwd-long");
	click(&al, 1, t);
	CHECK(al.screen == SCR_PASSWD, "button 1 does nothing");
	r = click(&al, 2, t);
	CHECK(al.screen == SCR_CLOCK && r == AL_SAVE_TZ, "back %d %d", al.screen, r);

	/* the password screen leaves by itself after 30 s, the others 60 s */
	hold(&al, 2, 0, 100000);
	click(&al, 2, 102000);
	r = alarm_tick(&al, 1, 0, 0, 0, 102100 + 29000);
	CHECK(al.screen == SCR_PASSWD, "still %d", al.screen);
	r = alarm_tick(&al, 1, 0, 0, 0, 102100 + 30000);
	CHECK(al.screen == SCR_CLOCK && !r, "timeout %d %d", al.screen, r);
	click(&al, 2, 200000);
	click(&al, 1, 200500);
	r = alarm_tick(&al, 1, 0, 0, 0, 200600 + 60000);
	CHECK(al.screen == SCR_CLOCK && r == AL_SAVE_ALARM, "menu timeout saves %d", r);

	alarm_init(&al);
	png(&al, "clock-unset");
}

int main(void)
{
	ux_fb_init(&fb, px, 128, 32, 1, pal, NULL, NULL);
	test_light();
	test_alarm_edit();
	test_fire();
	test_reload();
	test_tz_passwd();
	printf("%d checks, %d failed\n", checks, fails);
	return !!fails;
}
