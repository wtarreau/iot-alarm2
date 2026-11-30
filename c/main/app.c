/* SPDX-License-Identifier: MIT */
/*
 * iot-alarm on ESP8266/ESP8285 over espux, with esh embedded for the
 * console and telnet: the alarm logic of alarm.c given its buttons, its
 * lamp, its OLED and the time, plus three shell commands:
 *
 *   alarm [HH:MM | on | off]     the alarm time (saved)
 *   light [off | faint | sunrise | full | faint-level n]
 *   tz [POSIX-TZ]                the time zone (saved), e.g.
 *                                CET-1CEST,M3.5.0,M10.5.0/3
 *
 * Settings live in NVS (espux's ux_kv_*, namespace "alarm"), next to the
 * Wi-Fi's and esh's telnet password: no file system is needed.
 *
 * The main task runs the clock after starting esh: buttons polled every
 * 10 ms, the rest every 100 ms, as appli.lua's timers did.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "espux_hw.h"
#include "espux_net.h"
#include "espux_sys.h"
#include "espux_rtos.h"
#include "espux_oled.h"
#include "esh.h"
#include "sh_port.h"
#include "alarm.h"

#define PWM_HZ 200

static struct alarm al;
static SemaphoreHandle_t lock;          /* al is shared with the shells */
static char tz[64];                     /* POSIX TZ, "" = UTC */
static int tz_applied;                  /* al.tz_hours that tz gives */
static char pw[32];                     /* for the password screen */

static struct ux_oled oled;
static struct ux_fb fb;
static uint8_t px[128 * 64 / 8];
static uint32_t pal[2] = { 0x000000, 0xffffff };
static int have_oled;

/* ---- settings ---- */

static void save_alarm(void)
{
	char v[8];

	snprintf(v, sizeof(v), "%d", al.alarm);
	ux_kv_set("alarm", "alarm", v);
}

/* the hours east of UTC now in TZ s (DST included), from esh's clock */
static int tz_offset_hours(const char *s)
{
	char z[8];
	int v;

	esh_time_format(s, esh_port_time(), "%z", z, sizeof(z));
	v = atoi(z);            /* "+0130" -> 130 */
	return v / 100;
}

/* tz set to s and kept, the menu's hours following */
static void set_tz(const char *s, int save)
{
	snprintf(tz, sizeof(tz), "%s", s);
	al.tz_hours = tz_applied = tz_offset_hours(tz);
	if (save)
		ux_kv_set("alarm", "tz", tz);
}

/* the menu changed the hours: a plain offset replaces the TZ (and its
 * summer time rules: "tz" in the shell sets them again)
 */
static void tz_from_menu(void)
{
	if (al.tz_hours == tz_applied)
		return;
	snprintf(tz, sizeof(tz), "UTC%+d", -al.tz_hours);
	tz_applied = al.tz_hours;
}

static void load_settings(void)
{
	char v[64];

	if (ux_kv_get("alarm", "alarm", v, sizeof(v)) == UX_OK)
		al.alarm = atoi(v);
	if (ux_kv_get("alarm", "faint", v, sizeof(v)) == UX_OK)
		al.faint = atoi(v);
	if (ux_kv_get("alarm", "tz", v, sizeof(v)) != UX_OK)
		snprintf(v, sizeof(v), "%s", CONFIG_ALARM_TZ);
	set_tz(v, 0);
}

static void apply_saves(int r)
{
	if (r & AL_SAVE_ALARM)
		save_alarm();
	if (r & AL_SAVE_TZ)
		ux_kv_set("alarm", "tz", tz);
}

/* a telnet password the 7 segments can show, unless one was saved
 * (esh reads it from the same place when it starts)
 */
static void passwd_init(void)
{
	char p[9];
	int i;

	if (ux_kv_get("esh", "telnet_pw", pw, sizeof(pw)) == UX_OK && pw[0])
		return;
	for (i = 0; i < 8; i++)
		p[i] = ALARM_PW_SET[ux_random() % (sizeof(ALARM_PW_SET) - 1)];
	p[i] = 0;
	ux_kv_set("esh", "telnet_pw", p);
	snprintf(pw, sizeof(pw), "%s", p);
}

/* ---- shell commands ---- */

static int c_alarm(struct esh_ctx *c, int argc, char **argv)
{
	int h, m, r = 0;

	xSemaphoreTake(lock, portMAX_DELAY);
	h = alarm_h(&al);
	m = alarm_m(&al);
	if (argc == 2 && !strcmp(argv[1], "off")) {
		/* as the menu does: the ones of the hour kept, 0 as -10 */
		if (h >= 0)
			al.alarm = (h % 10 ? -(h % 10) : -10) * 60 + m;
	} else if (argc == 2 && !strcmp(argv[1], "on")) {
		if (h < 0)
			al.alarm = (h == -10 ? 0 : -h) * 60 + m;
	} else if (argc == 2 && sscanf(argv[1], "%d:%d", &h, &m) == 2 &&
	           h >= 0 && h < 24 && m >= 0 && m < 60) {
		al.alarm = h * 60 + m;
	} else if (argc != 1)
		r = 2;
	if (argc == 2 && !r) {
		save_alarm();
		al.dirty = 1;
	}
	h = alarm_h(&al);
	m = alarm_m(&al);
	xSemaphoreGive(lock);
	if (r)
		return esh_usage(c, argv[0]);
	if (h < 0)
		esh_printf(c, "off (-%d:%02d)\n", (10 - h) % 10, m);
	else
		esh_printf(c, "%02d:%02d\n", h, m);
	return 0;
}

static const char *const lnames[] = { "off", "faint", "sunrise", "full", "fading" };

static int c_light(struct esh_ctx *c, int argc, char **argv)
{
	unsigned long now = ux_ms();
	int i, lvl, st;
	esh_int v;

	if (argc == 3 && !strcmp(argv[1], "faint-level")) {
		if (esh_arg_int(c, argv[2], &v))
			return 1;
		if (v < 0 || v > 1023) {
			esh_eprintf(c, "light: faint-level 0 to 1023\n");
			return 1;
		}
		xSemaphoreTake(lock, portMAX_DELAY);
		al.faint = v;
		xSemaphoreGive(lock);
		ux_kv_set("alarm", "faint", argv[2]);
	} else if (argc == 2) {
		for (i = 0; i < 5 && strcmp(argv[1], lnames[i]); i++)
			;
		if (i == 4 || i == 5)
			return esh_usage(c, argv[0]);
		xSemaphoreTake(lock, portMAX_DELAY);
		alarm_light_set(&al, i == 3 ? LS_FULL : i, now);
		xSemaphoreGive(lock);
	} else if (argc != 1)
		return esh_usage(c, argv[0]);
	xSemaphoreTake(lock, portMAX_DELAY);
	lvl = alarm_level(&al, now);
	st = al.light;
	xSemaphoreGive(lock);
	esh_printf(c, "%s, level %d/1023 (%.2f%%), faint-level %d\n",
	          lnames[st], lvl, alarm_duty(lvl), al.faint);
	return 0;
}

static int c_tz(struct esh_ctx *c, int argc, char **argv)
{
	if (argc > 2)
		return esh_usage(c, argv[0]);
	xSemaphoreTake(lock, portMAX_DELAY);
	if (argc == 2) {
		set_tz(argv[1], 1);
		al.dirty = 1;
	}
	esh_printf(c, "%s (UTC%+d now)\n", tz[0] ? tz : "UTC", al.tz_hours);
	xSemaphoreGive(lock);
	/* this shell's own $TZ follows, for "date" */
	esh_setvar(c, "TZ", tz);
	return 0;
}

ESH_CMD_TABLE(alarm_cmds,
	{ "alarm", c_alarm, "alarm [HH:MM|on|off] - shows or sets the alarm time" },
	{ "light", c_light, "light [off|faint|sunrise|full|faint-level n] - the lamp" },
	{ "tz",    c_tz,    "tz [POSIX-TZ] - the clock's time zone, e.g. CET-1CEST,M3.5.0,M10.5.0/3" },
);

/* ---- hardware ---- */

static int oled_init(void)
{
	struct ux_oled_cfg cfg;

	memset(&cfg, 0, sizeof(cfg));
	cfg.addr = 0x3c;
	cfg.w = 128;
	cfg.h = CONFIG_ALARM_OLED_H;
	if (ux_i2c_open(CONFIG_ALARM_SDA, CONFIG_ALARM_SCL, 400000) != UX_OK ||
	    ux_oled_open(&oled, &cfg) != UX_OK ||
	    ux_oled_fb_init(&oled, &fb, px, pal) != UX_OK)
		return -1;
	return 0;
}

static void clock_loop(void)
{
	static struct ux_deb b[2];
	static const int pins[2] = { CONFIG_ALARM_BTN1, CONFIG_ALARM_BTN2 };
	unsigned long now, next = 0;
	int i, r, lvl, last_lvl = -1, wd, h, m, s, scr = -1;
	enum ux_deb_event ev;
	char t[16];

	for (i = 0; i < 2; i++) {
		ux_pin_mode(pins[i], UX_IN);
		ux_pin_mode(pins[i], UX_UP);
		/* taps between two polls caught by interrupt, as esh does */
		ux_pin_latch(pins[i], UX_FALL);
		ux_deb_init(&b[i], 0);
	}
	for (;;) {
		now = ux_ms();
		r = 0;
		xSemaphoreTake(lock, portMAX_DELAY);
		for (i = 0; i < 2; i++) {
			/* a latched edge reads as pressed, once */
			int lv = ux_pin_latched(pins[i]) ? 0 : ux_pin_read(pins[i]);

			while ((ev = ux_deb_poll(&b[i], lv, now)) != UX_DEB_NONE)
				r |= alarm_button(&al, i + 1, ev, now);
		}
		if ((long)(now - next) >= 0) {
			next = now + 100;
			/* the clock is set once SNTP answered (after 2024) */
			if (esh_port_time() > 1704067200LL) {
				esh_time_format(tz, esh_port_time(), "%w %H %M %S", t, sizeof(t));
				sscanf(t, "%d %d %d %d", &wd, &h, &m, &s);
				wd++;
			} else {
				wd = h = m = 0;
				s = now / 1000 % 60;
			}
			r |= alarm_tick(&al, wd, h, m, s, now);
			lvl = alarm_level(&al, now);
			if (lvl != last_lvl && ux_pwm(CONFIG_ALARM_PWM, PWM_HZ, alarm_duty(lvl)) == UX_OK)
				last_lvl = lvl;
		}
		tz_from_menu();
		if (al.screen == SCR_PASSWD && scr != SCR_PASSWD) {
			if (ux_kv_get("esh", "telnet_pw", pw, sizeof(pw)) != UX_OK)
				pw[0] = 0;
			al.passwd = pw[0] ? pw : NULL;
		}
		scr = al.screen;
		if (have_oled && alarm_draw(&al, &fb, 0))
			ux_fb_flush(&fb);
		apply_saves(r);
		xSemaphoreGive(lock);
		ux_sleep_ms(10);
	}
}

/* ---- startup ---- */

void app_main(void)
{
	struct esh_config cfg = ESH_CONFIG_DEFAULT();

	ux_hw_init();
	lock = xSemaphoreCreateMutex();
	alarm_init(&al);
	/* the lamp off first: GPIO14 floats at reset */
	ux_pwm(CONFIG_ALARM_PWM, PWM_HZ, 0);
	have_oled = oled_init() == 0;
	if (!have_oled)
		printf("alarm: no OLED\n");

	if (ux_nvs_init(1) != UX_OK)
		printf("alarm: NVS cannot be used, settings will not be kept\n");
	load_settings();
	passwd_init();

	if (ux_wifi_start() == UX_OK) {
		if (ux_wifi_join(NULL, NULL) == UX_ENOENT && CONFIG_ALARM_WIFI_SSID[0])
			ux_wifi_join(CONFIG_ALARM_WIFI_SSID, CONFIG_ALARM_WIFI_PASSWORD);
		if (CONFIG_ALARM_NTP_SERVER[0])
			ux_ntp_start(CONFIG_ALARM_NTP_SERVER);
	} else
		printf("alarm: Wi-Fi cannot start\n");

	esh_register(&alarm_cmds);
	cfg.autorun = NULL;             /* no file system */
	cfg.tz = tz;
	esh_start(&cfg);

	clock_loop();
}
