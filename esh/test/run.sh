#!/bin/sh
# Runs esh/alarm on esh's Unix port with the ESP8266's limits, the board
# commands stubbed (button wait from a queue of timed events, pwm and
# its fades computed, date faked; kv is the real one, in
# out/kv) and $MS replaced by a fake clock. "disp" is the real one,
# drawing PNG files in out/.
#   ESH=/path/to/esh sh esh/test/run.sh
set -e
cd "$(dirname "$0")"
ESH=${ESH:-esh}
rm -rf out; mkdir out
# NC counts the full redraws. The clock at the end of the program runs
# as main(), called again for each step of the test, the state kept
sed -e 's/\bMS\b/NOW/g' -e 's/disp clear/disp clear; NC+=1/' \
    -e 's/sleep 0\.05/NOW+=50/g' \
    -e '/^# ---- the clock/a main() {' -e '/^# ---- the clock/,$s/exit 1;/return 1;/' \
    ../alarm > out/alarm
echo '}' >> out/alarm
cat > out/stubs <<'EOF'
NOW=0 T0=$((5*3600+44*60+58)) NC=0
# button wait: 100 ms pass; the next event of Q ("ms:pin:event ...") if
# due. Not buttons: "ms:kv:key=value", a "kv set alarm" from telnet while
# main runs; "ms:skip:n", n more ms gone (a slow turn of the loop)
button() {
 [ "$1" = add ] && return 0
 NOW+=100
 [ -z "$Q" ] && return 1
 set -- $Q; e=$1
 t=${e%%:*}; ((t>NOW)) && return 1
 r=${e#*:}; PIN=${r%%:*}; EVENT=${r#*:}
 shift; Q="$*"
 case $PIN in
 kv) kv set alarm ${EVENT%%=*} ${EVENT#*=}; return 1 ;;
 skip) NOW+=$EVENT; return 1 ;;
 esac
 return 0
}
# a Tuesday in 2026 from 05:44:58 UTC (local time is UTC + TZ hours)
date() {
 o=0
 case "$TZ" in UTC-*) o=${TZ#UTC-} ;; UTC+*) o=-${TZ#UTC+} ;; "") o=0 ;; *) o=1 ;; esac
 s:=T0+NOW/1000+o*3600
 YEAR=2026 WDAY=2; TZOFF:=o*3600; HOUR:=s/3600%24; MIN:=s/60%60; SEC:=s%60
}
# pwm on pin 14 at 200 Hz, duties in 1/100 %: from P0 at PT to P1 in
# PMS ms, PQ along a square law; D: the duty at NOW. pwm has its own
# copy: the real one is a builtin, which nests no deeper
P0=-1 P1=-1 PT=0 PMS=0 PQ=0 PN=0 PWMLOG= POFF=-1 PRESTORE=-1
duty() {
 e:=NOW-PT
 if ((PMS==0 || e>=PMS)); then D=$P1
 elif ((PQ==0)); then D:=P0+(P1-P0)*e/PMS
 else
  a=0; while ((a*a<P0)); do a+=1; done
  b=0; while ((b*b<P1)); do b+=1; done
  a:=a+(b-a)*e/PMS; D:=a*a
 fi
}
pwm() {
 PN+=1
 PWMLOG="$PWMLOG $NOW:$*"
 if [ "$1" = fade ]; then
  shift; q=0; [ "$1" = -q ] && { q=1; shift; }
  e:=NOW-PT
  if ((PMS==0 || e>=PMS)); then D=$P1
  elif ((PQ==0)); then D:=P0+(P1-P0)*e/PMS
  else
   a=0; while ((a*a<P0)); do a+=1; done
   b=0; while ((b*b<P1)); do b+=1; done
   a:=a+(b-a)*e/PMS; D:=a*a
  fi
  P0=$D PT=$NOW PMS=$2 PQ=$q; P1:=$3*100
 else
  if [ "$3" = 0 ]; then POFF=$NOW; else PRESTORE=$NOW; fi
  case $3 in *us) P1:=${3%us}*2 ;; *) P1:=$3*100 ;; esac
  P0=$P1 PMS=0 PQ=0
 fi
}
# oled: the panel answers from OLEDAT (ms of NOW), its contrast in CTS
OLEDAT=0 CTS=none
oled() { ((NOW>=OLEDAT)) || return 1; [ "$1" != contrast ] || CTS=$2; }
# ip: the board's address from WIFI (ms of NOW, -1: never)
WIFI=-1
ip() { ((WIFI>=0 && NOW>=WIFI)) || return 1; IP=192.168.1.42; echo $IP; }
snap() { disp save "$1.png"; }
# "while true" ends at END
true() { ((NOW<END)); }
# at hh:mm:ss[.d]: when the clock shows that local time (UTC+1, the
# test's time zone), in ms of NOW: for END and the events of Q, e.g.
#   Q="$(at 06:45:01.7):12:short"; END=$(at 06:45:02); main
at() {
 xt=${1%.*} xd=0
 [ "$xt" = "$1" ] || xd=${1#*.}
 xh=${xt%%:*} xr=${xt#*:}; xm=${xr%%:*} xs=${xr#*:}
 xh=${xh#0} xm=${xm#0} xs=${xs#0}
 echo $(( (xh*3600 + xm*60 + xs - 3600 - T0) * 1000 + xd*100 ))
}
check() { duty; if (( $1 )); then echo "ok   $2 [duty $D]"; else echo "FAIL $2 ($1) [duty $D]"; FAILS+=1; fi; }
FAILS=0
EOF
cat > out/test <<'EOF'
source stubs
kv set esh telnet_pw ab3dfh7y
TZ=UTC-1
source alarm
disp output png screen.png 128 32
# 1 s in: clock; 06:45 local after 2 s; Wi-Fi up meanwhile
WIFI=$(at 06:44:59.7)
END=$(at 06:44:59.5); main; snap clock
check "NIP==1" "no Wi-Fi at start: the address said later"
kv get alarm low l; kv get alarm high h; kv get alarm fade f
kv get alarm alarm a; kv get alarm tz z; [ "$z" = UTC-1 ] && ok=1 || ok=0
kv get alarm stay st
check "LS==0 && D==0 && TZH==1 && AL==-600" "idle at start, lamp off, no settings"
kv get alarm contrast ct
check "a==-600 && ok && l==50 && h==100 && f==30000 && st==1800000 && ct==50" "all settings preset in kv: $a $z $l $h $f $st $ct"
check "CTS==50" "the panel's contrast set at start ($CTS)"
# a new contrast: applied at the next minute
kv set alarm contrast 10
# button 1: low, again: off
Q="$(at 06:44:59.7):12:short"; END=$(at 06:45:00); main
check "LS==1 && D==5000" "low (50 %)"
check "CTS==10" "contrast 10 from kv at the minute ($CTS)"
Q="$(at 06:45:00.2):12:short"; END=$(at 06:45:00.5); main
check "LS==0 && D==0" "off again"
check "NIP==0" "Wi-Fi up: the address said at the next second ($IP)"
# alarm screen, set 06:47: tens of hours 0 (from off), digit 5 seven
# times... go to digit 5 (short b2), +7 minutes, digit 4 +4 = 06:47 needs
# digit 2 +6: b2 x3 from digit 5 -> 4 -> 2
Q="$(at 06:45:00.7):13:short $(at 06:45:00.8):12:short"; END=$(at 06:45:01); main
check "SCR==1 && AL==0" "alarm screen, 00:00 ($AL)"
Q="$(at 06:45:01.1):13:short $(at 06:45:01.2):12:short $(at 06:45:01.3):12:short $(at 06:45:01.4):12:short $(at 06:45:01.5):12:short $(at 06:45:01.6):12:short $(at 06:45:01.7):12:short $(at 06:45:01.8):12:short"
END=$(at 06:45:02); main
check "AL==7" "00:07 ($AL)"
Q="$(at 06:45:02.1):13:short $(at 06:45:02.2):12:short $(at 06:45:02.3):12:short $(at 06:45:02.4):12:short $(at 06:45:02.5):12:short $(at 06:45:02.6):13:short"; END=$(at 06:45:02.8); main
check "AL==47 && DIG==2" "00:47, digit 2 ($AL $DIG)"
snap alarm-digit2
for i in 1 2 3 4 5 6; do Q="$Q $(($(at 06:45:02.8)+i*100)):12:short"; done; END=$(at 06:45:03.6); main
check "AL==6*60+47" "06:47 ($AL)"
Q="$(at 06:45:04.7):13:long"; END=$(at 06:45:05); main
check "SCR==0 && CHG==0" "saved, back to the clock"
kv get alarm alarm saved
check "saved==407" "alarm in kv ($saved)"
# time zone: long b2, +1 -> UTC+2, short -> password, short -> clock
Q="$(at 06:45:06.1):13:long $(at 06:45:06.4):12:short"; END=$(at 06:45:06.6); main
check "SCR==2 && TZH==2" "tz +2 ($TZH)"
snap tz
Q="$(at 06:45:06.8):13:short"; END=$(at 06:45:07); main
[ "$PW" = ab3dfh7y -a "$IP" = 192.168.1.42 ] && ok=1 || ok=0
check "SCR==3 && ok" "address and password screen ($IP, $PW)"
snap passwd
Q="$(at 06:45:07.2):13:short"; END=$(at 06:45:07.4); main
kv get alarm tz tz
check "SCR==0" "back to the clock, tz in kv: $tz"
# a password longer than a line: in 8x8 on two; Wi-Fi lost
kv set esh telnet_pw Secret-Pass-0123456789; WIFI=-1
Q="$(at 06:45:07.6):13:long $(at 06:45:07.8):13:short"; END=$(at 06:45:08); main
[ "$IP" = "no Wi-Fi" ] && ok=1 || ok=0
check "SCR==3 && ok" "password screen again ($IP, $PW)"
snap passwd-text
Q="$(at 06:45:08.2):13:short"; END=$(at 06:45:08.4); main
# telnet: tz is read again at the next second, the other settings at
# the next minute (second 0 local)
Q="$(at 06:45:08.7):kv:tz=UTC-1"
END=$(at 06:45:09.5); main
[ "$TZ" = UTC-1 ] && ok=1 || ok=0
check "ok && TZH==1" "tz read at the second ($TZ)"
# (the tz read at 06:45:09 moved the local minute: all read at 06:45:10)
Q="$(at 06:45:10.2):kv:low=30 $(at 06:45:10.3):12:short"; END=$(at 06:45:59.9); main
check "LS==1 && D==5000 && LOW==50" "low set to 30: still 50 % until the minute ($LOW)"
END=$(at 06:46:00.5); main
check "LOW==30 && LS==1 && D==3000" "low read at 06:46:00, applied while lit"
kv set alarm low 122us; Q="$(at 06:46:00.7):12:short"; END=$(at 06:46:01); main
check "LS==0 && D==0" "off"
# the alarm at 06:47:00 local comes 122 s after the start
END=$(at 06:46:59.9); main
check "LS==0" "idle at 06:46:59"
snap clock-0646
check "OM==6*60+46" "clock redrawn per minute, colon per second"
n=$PN; END=$(at 06:47:00.5); main
check "LS==2 && PN==n+1" "sunrise started at 06:47:00 ($LS), one pwm command"
[ "$LOW" = 122us ] && ok=1 || ok=0
check "ok" "low read again at 06:47:00 ($LOW)"
END=$(at 06:47:15.1); main
check "LS==2 && D>2200 && D<2800" "half way"
END=$(at 06:47:30.5); main
check "LS==3 && D==10000 && PN==n+1" "full, no more pwm commands"
Q="$(at 06:47:30.7):12:short"; END=$(at 06:47:31); main
check "LS==4" "button 1: next state, fading ($LS)"
END=$(at 06:47:46); main
check "LS==4 && D>2200 && D<2800" "fading half way"
END=$(at 06:48:01.5); main
check "LS==0 && D==0" "faded out"
# high 80 %, fade 10 s, read at 06:49:00: then button 1 long, a sunrise
kv set alarm high 80; kv set alarm fade 10000
Q="$(at 06:49:00.3):12:long"; END=$(at 06:49:05.4); main
check "LS==2 && D>1800 && D<2200" "high 80, fade 10 s: half way"
END=$(at 06:49:10.9); main
check "LS==3 && D==8000" "high reached"
Q="$(at 06:49:11.2):kv:high=60"; END=$(at 06:49:11.5); main
check "LS==3 && D==8000" "high changed: not before the next minute"
# a turn of the loop from 06:49:59.6 to 06:50:01.1: second 0 missed
Q="$(at 06:49:59.5):skip:1400"; END=$(at 06:50:01.5); main
check "LS==3 && D==6000" "high changed while lit, at 06:50:01 (second 0 missed)"
# stay 70 s, read at 06:51:00: the top (since 06:49:10) ends, fading out
Q="$(at 06:50:30):kv:stay=70000"; END=$(at 06:51:00.5); main
check "LS==4 && ACK==0" "stay 70 s: fading out after 70 s at the top, no pulse ($LS)"
END=$(at 06:51:11); main
check "LS==0 && D==0" "faded out after stay"
kv set alarm stay 1800000
# an alarm set from telnet for 06:52: the alarm menu shows it at once
kv set alarm alarm $((6*60+52)); Q="$(at 06:51:11.3):13:short"; END=$(at 06:51:11.5); main
check "SCR==1 && AL==412" "alarm menu: telnet's 06:52 shown at once ($AL)"
snap alarm-from-telnet
# leaving without a change; read at 06:51:00, fires at 06:52:00
Q="$(at 06:51:11.7):13:long"; END=$(at 06:51:59.9); main
check "LS==0 && AL==412" "alarm from telnet read, idle at 06:51:59"
END=$(at 06:52:00.5); main
check "LS==2" "alarm from telnet: sunrise at 06:52:00 ($LS)"
# button 1 during the sunrise: at the top at once, the fade stopped
Q="$(at 06:52:03):12:short"; END=$(at 06:52:03.3); main
check "LS==3 && D==6000 && PMS==0" "button 1 in the sunrise: high at once, fade cancelled"
# full -> fade: a 50 ms off pulse, then full and the configured fade
PWMLOG=; POFF=-1 PRESTORE=-1; Q="$(at 06:52:03.5):12:short"; END=$(at 06:52:03.6); main
case "$PWMLOG" in
  *"14 200 0 "*"14 200 $HIGH "*"fade -q 14 $FADE 0"*) ok=1 ;;
  *) ok=0 ;;
esac
check "ok && LS==4 && PMS==$FADE && POFF>=0 && PRESTORE-POFF==50" "full -> fade: 50 ms off pulse, then fade from full ($PWMLOG)"
# a second press during fading still turns it off at once
Q="$(at 06:52:08):12:short"; END=$(at 06:52:08.3); main
check "LS==0 && D==0 && PMS==0" "button 1 in the fade out: off at once, fade cancelled"
# button 2 held out of the alarm menu: its repeats redraw nothing (one
# redraw to open the menu, one to leave), button 1 held on the clock
# neither (one for its long press)
NC=0; Q="$(at 06:52:08.5):13:short $(at 06:52:08.7):13:long $(at 06:52:08.9):13:repeat $(at 06:52:09.1):13:repeat $(at 06:52:09.3):13:repeat"
Q="$Q $(at 06:52:09.7):12:long $(at 06:52:09.9):12:repeat $(at 06:52:10.1):12:repeat"; END=$(at 06:52:10.2); main
check "SCR==0 && LS==2 && NC==3" "repeats ignored where they do nothing: $NC redraws"
# button 1 repeats in the time zone menu: long +1, two repeats +2
Q="$(at 06:52:10.3):13:long $(at 06:52:10.5):12:long $(at 06:52:10.7):12:repeat $(at 06:52:10.9):12:repeat"; END=$(at 06:52:11); main
check "SCR==2 && TZH==4" "button 1 repeats in a menu (UTC+$TZH)"
# long button 1 is a manual fade test: leave the menu, restart a
# running sunrise from off, then turn the full light off at once
Q="$(at 06:52:11.2):13:long"; END=$(at 06:52:11.4); main
check "SCR==0" "back to the clock for the long-press fade test"
PWMLOG=; POFF=-1 PRESTORE=-1; Q="$(at 06:52:11.5):12:long"; END=$(at 06:52:11.7); main
case "$PWMLOG" in
  *"14 200 0 "*"fade -q 14 $FADE $HIGH"*) ok=1 ;;
  *) ok=0 ;;
esac
check "ok && LS==2 && RE==0 && P0==0 && PMS==$FADE" "long press during fade-in restarts from off ($PWMLOG)"
END=$(at 06:52:22); main
check "LS==3 && D==$((HIGH*100))" "manual fade-in reaches full brightness"
Q="$(at 06:52:22.2):12:long"; END=$(at 06:52:22.4); main
check "LS==0 && D==0 && PMS==0" "long press while lit: instant off"
disp output close
echo "$FAILS failure(s)"
EOF
# the real autorun: "exec alarm" runs the clock in its place, the
# program as it is (no main()), in a directory of its own
mkdir out/boot
cp ../autorun out/stubs out/boot/
sed -e 's/\bMS\b/NOW/g' ../alarm > out/boot/alarm
cat > out/boot/boot <<'EOF'
source stubs
kv set esh telnet_pw ab3dfh7y
TZ=UTC-1
WIFI=0
# the panel silent at power-up, answering at 06:44:59
OLEDAT=$(at 06:44:59)
disp output png boot.png 128 32
# 06:45:00 local after 2 s
END=$(at 06:45:00.5)
true() {
 ((NOW<END)) && return 0
 ((SCR==0 && OM==6*60+45)) && echo "ok   autorun: the clock ran" || echo "FAIL autorun"
 ((NIP==0)) && echo "ok   autorun: Wi-Fi up, the address said at once" || echo "FAIL autorun: address"
 ((NOL==0)) && echo "ok   autorun: a late OLED found at the next minute" || echo "FAIL autorun: OLED ($NOL)"
 ((CTS==50)) && echo "ok   autorun: its contrast set once found" || echo "FAIL autorun: contrast ($CTS)"
 disp output close
 return 1
}
exec autorun
echo "FAIL autorun: exec alarm returned"
EOF
cd out && ESPUX_KV=$PWD/kv "$ESH" test && cd boot && ESPUX_KV=$PWD/kv "$ESH" boot
