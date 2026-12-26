# iot-alarm2 - port of iot-alarm to esh + espux

A sunrise alarm clock for an ESP8285: lamp on PWM, two buttons, SSD1306 128x32
OLED with 7-segment digits, SNTP time, telnet/serial shell. Implemented both in
native C and in shell, though only the shell version is used, since much more
convenient and supporting OTA updates.

The original version ([../iot-alarm](https://github.com/wtarreau/iot-alarm/))
written in Lua with NodeMCU was converted to shell on esh + espux without any
hardware change.

![Installed project](assets/installed.jpg)

```text
  doc/DESIGN.txt  initial design rules
  doc/NOTES.txt   findings, measurements, comparison, recommendation
                  (read this first)
  doc/            schematics, digits design, flashing instructions
  c/              the alarm in native C, with esh embedded
  esh/            the alarm as an esh script
```

Wiring (the same as ../iot-alarm's conf/board.lua; ESP8285 GPIO numbers,
Wemos D1 mini labels for reference):

```text
  GPIO4  (D2)  OLED SDA     SSD1306 128x32, I2C address 0x3c
  GPIO5  (D1)  OLED SCL
  GPIO12 (D6)  button 1     to GND, internal pull-up: light, +1 in menus
  GPIO13 (D7)  button 2     to GND, internal pull-up: menus
  GPIO14 (D5)  lamp         PWM at 200 Hz, high = lit, to the lamp's driver
  GPIO2  (D4)  board LED    not used (lit at 0)
  GPIO16 (D0)  to RST       through 1 kOhm, only for esh's "deepsleep"
                            (the clock does not use it): with a plain
                            wire the ESP8285 woke up but hung in its ROM
                            ("ets_main.c" at 74880 baud)
```

![Installed project](assets/flashing.jpg)
![Installed project](assets/esp8285.jpg)

Holding button 1 at power-up skips B's autorun (iot-core's recovery()).
GPIO14 floats from reset until the firmware drives it low: the lamp's
driver needs a pull-down if a flash of light at boot matters.

Where each option takes them:

```text
  A  menuconfig, menu "iot-alarm" (c/main/Kconfig.projbuild): these are
     the defaults.
  B  the stock esh firmware's menuconfig: "espux board" > SSD1306 OLED on
     (128x32, 0x3c, SDA 4, SCL 5 are the defaults; without it the script
     stops at once, saying so). esh/alarm sets the buttons and the lamp at
     its top (B1 B2 LP) and follows the buttons itself ("button add"),
     but set esh's "Push buttons followed from startup" to "12,13" too
     (empty by default): only then does holding button 1 at power-up
     skip autorun.
```

Settings, in esh's "kv" store, namespace "alarm", the same for both
options (A's tz defaults to its menuconfig's instead of esh's). All are
written with their default at boot when missing, so that
"kv list alarm" shows them all. They can be changed from telnet with
`"kv set alarm <key> <value>"`: on its clock screen, the clock reads tz
again every second, the others when the second turns to 0, just before
it checks the alarm, so a change counts from the next minute. The alarm
menu reads alarm when it opens, so it shows a change made just before:

```text
  alarm  -600   the alarm, in minutes after midnight in local time
                (7:30 = 450); negative = off, as the alarm menu stores
                it, keeping the ones of the hour: -h*60+m for h from 1
                to 9, hour 0 as -10 (-313 is 6:47 or 16:47 off, -600 is
                0:00 off). Just write a time back to turn it on
  tz     $TZ    the time zone, POSIX (e.g. CET-1CEST,M3.5.0,M10.5.0/3);
                the default is esh's own TZ setting, else UTC0. The menu
                writes plain offsets, e.g. UTC-2 for 2 hours east of UTC
  low    50     button 1's light level, as "pwm" takes a duty: 50 (%),
                or 122us for very low levels (200 Hz: 5000us = 100 %)
  high   100    the top of the sunrise, same units
  fade   30000  the sunrise's and the fade out's time, in ms
  stay   1800000  how long the light stays at the top after a sunrise,
                in ms (30 min), before fading out
  contrast 50   the OLED's contrast, 0 to 100 (0 may leave it dark):
                applied at the next minute, as the others
```

On the clock, a button 1 short press from full brightness starts an
acknowledged fade-out: 50 ms off, restore full, then fade with `fade`.
The automatic fade after `stay` does not pulse; a press during an existing
fade still turns the light off at once. In the shell version, long press
from off/low starts fade-in, during fade-in restarts it from off, and while
lit/fading turns the lamp off instantly. The C fallback keeps its previous
long-press mapping.

About tz: it is the POSIX TZ format, the one Linux reads in $TZ. Central
Europe, for example:

```text
  CET-1CEST,M3.5.0,M10.5.0/3
  |  | |    |       |      +- /3: at 03:00 local time (default 02:00)
  |  | |    |       +-------- summer time ends: October, last Sunday
  |  | |    +---------------- summer time starts: March, last Sunday
  |  | +--------------------- summer zone's name, 1 hour ahead by default
  |  +----------------------- offset: -1 means UTC+1 (the sign is inverted)
  +-------------------------- winter zone's name
```

Mm.w.d is a day by rule: month m (1-12), week w (1-5, 5 = the last one
in the month), weekday d (0 = Sunday to 6). Other examples:

```text
  EST5EDT,M3.2.0,M11.1.0   US east coast (second Sunday of March to the
                           first Sunday of November)
  UTC0                     UTC, no summer time
  UTC-2                    UTC+2 all year (what the time zone menu writes)
```

With rules, the clock changes to and from summer time by itself; with a
plain offset it has to be changed twice a year.

Also kept by esh itself: the telnet password (namespace "esh", key
telnet_pw: "kv get esh telnet_pw" shows it) and the
Wi-Fi network ("wifi connect ssid password" remembers it).

Updating the clock from telnet (B): fetch the new script, then hang up
the console's shell, the clock's, always process 1 as init on Unix: the
console makes a new shell, which runs autorun again, all the old clock
held freed:

```sh
  http recv http://192.168.1.10:8000/alarm alarm
  kill -HUP 1
```

"exec alarm &" would run it in the background instead, but its task's
stack takes 10 kB more, which the ESP8285 cannot spare with a telnet
session open.

Testing the buttons on the board: upload esh/debug, then in a shell

```text
  . debug
  held      how long each press lasts, short (< 1 s) or long; works
            while the clock runs. ^C ends.
  events    what the clock receives (short, long, repeat); stop the
            clock first (^C on the console, "kill -HUP" of the console's
            shell restarts it).
```

Option A also has "light [off|low|sunrise|high|fade]" to drive the lamp
from a shell; the settings above replaced its former "alarm" and "tz"
commands.

Tests (no hardware needed):

```sh
  make -C c/test                          # A: logic + screens as PNG
  sh esh/test/build-esh.sh esh/test/esh8266 # B: esh for Unix, 8266 limits
  ESH=$PWD/esh/test/esh8266 sh esh/test/run.sh
```

Option A's firmware (ESP8266_RTOS_SDK 3.4, SDKCONFIG must be absolute):

```sh
  cd c && idf.py -B build -D SDKCONFIG=$PWD/build/sdkconfig build
```
