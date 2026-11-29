/* SPDX-License-Identifier: MIT */
/*
 * Host test of the alarm clock's logic (../main/alarm.c): button
 * sequences, the sunrise curve, the alarm firing, timeouts, and each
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

/* a short press: press then release */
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

static void test_light(void)
{
	struct alarm al;
	unsigned long t = 1000;

	alarm_init(&al);
	CHECK(alarm_level(&al, t) == 0, "idle");
	click(&al, 1, t);
	CHECK(al.light == LS_FAINT && alarm_level(&al, t) == 160, "faint %d", al.light);
	click(&al, 1, t + 500);
	CHECK(al.light == LS_IDLE, "off again %d", al.light);

	/* long press from idle: press -> faint, long -> sunrise */
	t = 10000;
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	alarm_button(&al, 1, UX_DEB_LONG, t + 1000);
	alarm_button(&al, 1, UX_DEB_STOP, t + 1100);
	CHECK(al.light == LS_FULL_START, "sunrise %d", al.light);
	t += 1000;
	CHECK(alarm_level(&al, t + 15000) == 511, "half way %d", alarm_level(&al, t + 15000));
	CHECK(alarm_level(&al, t + 30000) == 1023 && al.light == LS_FULL, "full");
	CHECK(alarm_level(&al, t + 30000 + 1799999) == 1023, "still full");
	CHECK(alarm_level(&al, t + 30000 + 1800000 + 15000) == 512, "ramp down %d",
	      alarm_level(&al, t + 30000 + 1800000 + 15000));
	CHECK(alarm_level(&al, t + 30000 + 1800000 + 30000) == 0 && al.light == LS_IDLE, "done");

	/* a level asked late jumps straight through the states */
	alarm_light_set(&al, LS_FULL_START, 0);
	CHECK(alarm_level(&al, 3600000) == 0 && al.light == LS_IDLE, "late %d", al.light);

	/* quadratic duty */
	CHECK(alarm_duty(0) == 0 && alarm_duty(1023) == 100, "duty ends");
	CHECK(alarm_duty(160) > 2.4 && alarm_duty(160) < 2.5, "faint duty %f", alarm_duty(160));
}

static void test_alarm_edit(void)
{
	struct alarm al;
	unsigned long t = 1000;
	int r;

	alarm_init(&al);
	click(&al, 2, t);
	CHECK(al.screen == SCR_ALARM && al.digit == 1, "alarm screen");
	png(&al, "alarm-off");

	/* tens of hours from "off" (-10): 0, 10, 20, then off again */
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	CHECK(alarm_h(&al) == 0, "h %d", alarm_h(&al));
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	CHECK(alarm_h(&al) == 20, "h %d", alarm_h(&al));
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	CHECK(alarm_h(&al) == -10, "h %d", alarm_h(&al));
	alarm_button(&al, 1, UX_DEB_PRESS, t);  /* 00:00 */

	/* digits right to left: 5, 4, 2, 1 */
	click(&al, 2, t);
	CHECK(al.digit == 5, "digit %d", al.digit);
	click(&al, 2, t);
	CHECK(al.digit == 4, "digit %d", al.digit);
	alarm_button(&al, 1, UX_DEB_PRESS, t);  /* 3 x 10 min */
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	click(&al, 2, t);
	CHECK(al.digit == 2, "digit %d", al.digit);
	hold(&al, 2 - 1, 5, t);                 /* button 1 held: +1 +1 and 5 repeats */
	CHECK(alarm_h(&al) == 7 && alarm_m(&al) == 30, "07:30 %d:%d", alarm_h(&al), alarm_m(&al));
	png(&al, "alarm-0730");

	/* 15 then 25 > 23: off with the ones digit kept, shown "-5" */
	al.alarm = 5 * 60 + 30;
	al.digit = 1;
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	CHECK(alarm_h(&al) == -5 && alarm_m(&al) == 30, "off %d:%d", alarm_h(&al), alarm_m(&al));
	png(&al, "alarm-off-0530");
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	CHECK(alarm_h(&al) == 5, "on again %d", alarm_h(&al));

	/* ones of hours while off: -5 -> -6 ... -9 -> -10 -> -1 */
	al.alarm = -9 * 60;
	al.digit = 2;
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	CHECK(alarm_h(&al) == -10, "%d", alarm_h(&al));
	alarm_button(&al, 1, UX_DEB_PRESS, t);
	CHECK(alarm_h(&al) == -1, "%d", alarm_h(&al));

	al.alarm = 7 * 60 + 30;
	r = hold(&al, 2, 0, t);
	CHECK(al.screen == SCR_CLOCK && (r & AL_SAVE_ALARM), "saved, back %d %d", al.screen, r);
}

static void test_fire(void)
{
	struct alarm al;

	alarm_init(&al);
	al.alarm = 7 * 60 + 30;
	alarm_tick(&al, 2, 7, 29, 59, 1000);
	CHECK(al.light == LS_IDLE, "not yet");
	alarm_tick(&al, 2, 7, 30, 0, 2000);
	CHECK(al.light == LS_FULL_START, "fired %d", al.light);
	/* switched off at once: not started again in the same 2 s */
	click(&al, 1, 2100);    /* FULL_START -> FULL */
	alarm_light_set(&al, LS_IDLE, 2200);
	alarm_tick(&al, 2, 7, 30, 1, 3000);
	CHECK(al.light == LS_IDLE, "not again %d", al.light);
	/* nor before the clock is set */
	al.alarm = 0;
	alarm_tick(&al, 0, 0, 0, 0, 5000);
	CHECK(al.light == LS_IDLE, "no clock");
	/* off: never */
	al.alarm = -10 * 60;
	for (int h = 0; h < 24; h++)
		alarm_tick(&al, 1, h, 0, 0, 6000 + h);
	CHECK(al.light == LS_IDLE, "off");
}

static void test_tz_passwd(void)
{
	struct alarm al;
	unsigned long t = 1000;
	int r;

	alarm_init(&al);
	al.tz_hours = 1;
	al.passwd = "ab3dfh7y";
	al.wd = 3; al.h = 6; al.m = 45;
	png(&al, "clock");
	al.s = 1;
	png(&al, "clock-blink");

	hold(&al, 2, 0, t);
	CHECK(al.screen == SCR_TZ, "tz screen %d", al.screen);
	png(&al, "tz-1");
	click(&al, 1, t);
	CHECK(al.tz_hours == 2, "tz %d", al.tz_hours);
	hold(&al, 1, 2, t);     /* press, long, 2 repeats; stop adds nothing */
	CHECK(al.tz_hours == 6, "tz %d", al.tz_hours);
	al.tz_hours = 14;
	click(&al, 1, t);
	CHECK(al.tz_hours == -12, "wraps %d", al.tz_hours);
	png(&al, "tz-minus12");

	/* the new menu: short -> password, short -> clock */
	r = click(&al, 2, t);
	CHECK(al.screen == SCR_PASSWD && !r, "password %d %d", al.screen, r);
	png(&al, "passwd");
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
	alarm_button(&al, 1, UX_DEB_PRESS, 200500);
	r = alarm_tick(&al, 1, 0, 0, 0, 200500 + 60000);
	CHECK(al.screen == SCR_CLOCK && r == AL_SAVE_ALARM, "menu timeout saves %d", r);

	CHECK(alarm_seg7_safe("ab3dfh7y") && !alarm_seg7_safe("km9s"), "seg7 safe");
	alarm_init(&al);
	png(&al, "clock-unset");
}

int main(void)
{
	ux_fb_init(&fb, px, 128, 32, 1, pal, NULL, NULL);
	test_light();
	test_alarm_edit();
	test_fire();
	test_tz_passwd();
	printf("%d checks, %d failed\n", checks, fails);
	return !!fails;
}
