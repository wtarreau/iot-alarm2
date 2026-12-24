/* SPDX-License-Identifier: MIT */
/*
 * iot-alarm on ESP8266/ESP8285 over espux, with esh embedded for the
 * console and telnet: the alarm logic of alarm.c given its buttons, its
 * lamp, its OLED and the time, plus one shell command:
 *
 *   light [off | low | sunrise | high | fade]   the lamp, now
 *
 * Settings as esh/alarm keeps them, in kv namespace "alarm" (espux's
 * ux_kv_*, NVS: no file system needed), each one preset at boot when
 * missing so that "kv list alarm" shows them all:
 *   alarm  -600     minutes after midnight, local; < 0: off
 *   tz     the build's CONFIG_ALARM_TZ, POSIX
 *   low    50       button 1's level: % or "122us" (at 200 Hz)
 *   high   100      the sunrise's top, same units
 *   fade   30000    ms, the sunrise's and the fade out's
 *   stay   1800000  ms at the top
 * "kv set alarm ..." from a telnet session works as with esh/alarm: on
 * the clock screen tz is read again every second, the others at second
 * 0, the alarm also when its menu opens.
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
static char pw[64];                     /* for the password screen */
static char ipb[16];                    /* the address above it */

static struct ux_oled oled;
static struct ux_fb fb;
static uint8_t px[128 * 64 / 8];
static uint32_t pal[2] = { 0x000000, 0xffffff };
static int have_oled;

/* ---- settings ---- */

static const struct { const char *key, *def; } settings[] = {
	{ "alarm", "-600" },
	{ "tz",    CONFIG_ALARM_TZ },
	{ "low",   "50" },
	{ "high",  "100" },
	{ "fade",  "30000" },
	{ "stay",  "1800000" },
};

/* setting key in v, its default if missing */
static void get(const char *key, char *v, size_t size)
{
	size_t i;

	if (ux_kv_get("alarm", key, v, size) == UX_OK)
		return;
	for (i = 0; i < sizeof(settings) / sizeof(*settings); i++)
		if (!strcmp(settings[i].key, key))
			snprintf(v, size, "%s", settings[i].def);
}

/* a duty as "pwm" takes it: "50", "50%" or "122us" at PWM_HZ; def if
 * it is none
 */
static float duty(const char *s, float def)
{
	char *unit;
	long v = strtol(s, &unit, 10);

	if (unit == s || v < 0 || (*unit && strcmp(unit, "%") && strcmp(unit, "us")))
		return def;
	if (!strcmp(unit, "us"))
		v = v * PWM_HZ / 10000;
	return v > 100 ? 100 : v;
}

/* a time in ms, def if none */
static unsigned long ms(const char *s, unsigned long def)
{
	char *end;
	long v = strtol(s, &end, 10);

	return end == s || *end || v < 0 ? def : (unsigned long)v;
}

static void load_tz(void)
{
	get("tz", tz, sizeof(tz));
}

static void load_all(void)
{
	char v[64];

	get("alarm", v, sizeof(v));
	al.alarm = atoi(v);
	get("low", v, sizeof(v));
	al.low = duty(v, 50);
	get("high", v, sizeof(v));
	al.high = duty(v, 100);
	get("fade", v, sizeof(v));
	al.fade_ms = ms(v, 30000);
	get("stay", v, sizeof(v));
	al.stay_ms = ms(v, 1800000);
	load_tz();
}

/* every setting in kv, so that the user sees what can be set */
static void preset(void)
{
	char v[64];
	size_t i;

	for (i = 0; i < sizeof(settings) / sizeof(*settings); i++)
		if (ux_kv_get("alarm", settings[i].key, v, sizeof(v)) != UX_OK)
			ux_kv_set("alarm", settings[i].key, settings[i].def);
}

/* the hours east of UTC now in TZ s (DST included), from esh's clock */
static int tz_offset_hours(const char *s)
{
	char z[8];

	esh_time_format(s, esh_port_time(), "%z", z, sizeof(z));
	return atoi(z) / 100;   /* "+0130" -> 130 */
}

/* what alarm.c asked */
static void apply(int r)
{
	char v[8];

	if (r & AL_SET_TZ)      /* a plain offset, the DST rules dropped */
		snprintf(tz, sizeof(tz), "UTC%+d", -al.tz_hours);
	if (r & AL_SAVE_ALARM) {
		snprintf(v, sizeof(v), "%d", al.alarm);
		ux_kv_set("alarm", "alarm", v);
	}
	if (r & AL_SAVE_TZ)
		ux_kv_set("alarm", "tz", tz);
	if (r & AL_LOAD_ALL)
		load_all();
	if (r & AL_LOAD_TZ)
		load_tz();
	if (r & AL_LOAD_ALARM) {
		get("alarm", v, sizeof(v));
		al.alarm = atoi(v);
	}
	if (r & AL_LOAD_PW) {
		if (ux_kv_get("esh", "telnet_pw", pw, sizeof(pw)) != UX_OK)
			pw[0] = 0;
		al.passwd = pw;
		al.ip = ux_net_ip(1) ? ux_ip_str(ipb, ux_net_ip(1)) : NULL;
	}
}

/* ---- shell command ---- */

static const char *const lnames[] = { "off", "low", "sunrise", "high", "fade" };

static int c_light(struct esh_ctx *c, int argc, char **argv)
{
	unsigned long now = ux_ms();
	float lvl;
	int i, st;

	if (argc == 2) {
		for (i = 0; i < 5 && strcmp(argv[1], lnames[i]); i++)
			;
		if (i == 5)
			return esh_usage(c, argv[0]);
		xSemaphoreTake(lock, portMAX_DELAY);
		alarm_light_set(&al, i, now);
		xSemaphoreGive(lock);
	} else if (argc != 1)
		return esh_usage(c, argv[0]);
	xSemaphoreTake(lock, portMAX_DELAY);
	lvl = alarm_level(&al, now);
	st = al.light;
	xSemaphoreGive(lock);
	esh_printf(c, "%s, %.2f%%\n", lnames[st], lvl);
	return 0;
}

ESH_CMD_TABLE(alarm_cmds,
	{ "light", c_light, "light [off|low|sunrise|high|fade] - the lamp, levels from kv alarm" },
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
	/* which buttons repeat when held: button 1, to step digits */
	static const int repeats[2] = { 1, 0 };
	unsigned long now, next = 0;
	int i, wd, h, m, s, ip_shown = 0;
	float lvl, last_lvl = -1;
	enum ux_deb_event ev;
	char t[16];

	for (i = 0; i < 2; i++) {
		ux_pin_mode(pins[i], UX_IN);
		ux_pin_mode(pins[i], UX_UP);
		/* taps between two polls caught by interrupt, as esh does */
		ux_pin_latch(pins[i], UX_FALL);
		ux_deb_init(&b[i], 0);
		if (!repeats[i])
			b[i].repeat_ms = 0;
	}
	for (;;) {
		now = ux_ms();
		xSemaphoreTake(lock, portMAX_DELAY);
		for (i = 0; i < 2; i++) {
			/* a latched edge reads as pressed, once */
			int lv = ux_pin_latched(pins[i]) ? 0 : ux_pin_read(pins[i]);

			while ((ev = ux_deb_poll(&b[i], lv, now)) != UX_DEB_NONE)
				apply(alarm_button(&al, i + 1, ev, now));
		}
		int due = (long)(now - next) >= 0;
		if (due) {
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
			al.tz_hours = tz_offset_hours(tz);
			apply(alarm_tick(&al, wd, h, m, s, now));
			if (!ip_shown && ux_net_ip(1)) {
				printf("alarm: telnet %s, password %s\n", ux_ip_str(t, ux_net_ip(1)),
				       pw[0] ? pw : "-");
				ip_shown = 1;
			}
		}
		/* during the acknowledgement pulse, do not wait for the 100 ms
		 * clock turn: off, then restore the top and start the fade
		 */
		if (due || al.ack) {
			lvl = alarm_level(&al, now);
			if (lvl != last_lvl && ux_pwm(CONFIG_ALARM_PWM, PWM_HZ, lvl) == UX_OK)
				last_lvl = lvl;
		}
		if (have_oled && alarm_draw(&al, &fb, 0))
			ux_fb_flush(&fb);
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
	preset();
	load_all();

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

	/* esh made one if none was saved */
	apply(AL_LOAD_PW);
	printf("alarm: telnet password %s, waiting for Wi-Fi\n", pw[0] ? pw : "-");

	clock_loop();
}
