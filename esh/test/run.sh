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
# NC counts the full redraws
sed -e 's/\bMS\b/NOW/g' -e 's/disp clear/disp clear; NC+=1/' ../alarm > out/alarm
cat > out/stubs <<'EOF'
NOW=0 T0=$((5*3600+44*60+58)) NC=0
# button wait: 100 ms pass; the next event of Q ("ms:pin:event ...") if due
button() {
 [ "$1" = add ] && return 0
 NOW+=100
 [ -z "$Q" ] && return 1
 set -- $Q; e=$1
 t=${e%%:*}; ((t>NOW)) && return 1
 r=${e#*:}; PIN=${r%%:*}; EVENT=${r#*:}
 shift; Q="$*"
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
P0=-1 P1=-1 PT=0 PMS=0 PQ=0 PN=0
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
  case $3 in *us) P1:=${3%us}*2 ;; *) P1:=$3*100 ;; esac
  P0=$P1 PMS=0 PQ=0
 fi
}
oled() { return 0; }
snap() { disp save "$1.png"; }
# "while true" ends at END
true() { ((NOW<END)); }
check() { duty; if (( $1 )); then echo "ok   $2 [duty $D]"; else echo "FAIL $2 ($1) [duty $D]"; FAILS+=1; fi; }
FAILS=0
EOF
cat > out/test <<'EOF'
source stubs
kv set esh telnet_pw ab3dfh7y
TZ=UTC-1
source alarm
disp output png screen.png 128 32
# 1 s in: clock; 06:45 local after 2 s
END=1500; main; snap clock
kv get alarm low l; kv get alarm high h; kv get alarm fade f
kv get alarm alarm a; kv get alarm tz z; [ "$z" = UTC-1 ] && ok=1 || ok=0
kv get alarm stay st
check "LS==0 && D==0 && TZH==1 && AL==-600" "idle at start, lamp off, no settings"
check "a==-600 && ok && l==50 && h==100 && f==30000 && st==1800000" "all settings preset in kv: $a $z $l $h $f $st"
# button 1: low, again: off
Q="1700:12:short"; END=2000; main
check "LS==1 && D==5000" "low (50 %)"
Q="2200:12:short"; END=2500; main
check "LS==0 && D==0" "off again"
# alarm screen, set 06:47: tens of hours 0 (from off), digit 5 seven
# times... go to digit 5 (short b2), +7 minutes, digit 4 +4 = 06:47 needs
# digit 2 +6: b2 x3 from digit 5 -> 4 -> 2
Q="2700:13:short 2800:12:short"; END=3000; main
check "SCR==1 && AL==0" "alarm screen, 00:00 ($AL)"
Q="3100:13:short 3200:12:short 3300:12:short 3400:12:short 3500:12:short 3600:12:short 3700:12:short 3800:12:short"
END=4000; main
check "AL==7" "00:07 ($AL)"
Q="4100:13:short 4200:12:short 4300:12:short 4400:12:short 4500:12:short 4600:13:short"; END=4800; main
check "AL==47 && DIG==2" "00:47, digit 2 ($AL $DIG)"
snap alarm-digit2
for i in 1 2 3 4 5 6; do Q="$Q $((4800+i*100)):12:short"; done; END=5600; main
check "AL==6*60+47" "06:47 ($AL)"
Q="6700:13:long"; END=7000; main
check "SCR==0 && CHG==0" "saved, back to the clock"
kv get alarm alarm saved
check "saved==407" "alarm in kv ($saved)"
# time zone: long b2, +1 -> UTC+2, short -> password, short -> clock
Q="8100:13:long 8400:12:short"; END=8600; main
check "SCR==2 && TZH==2" "tz +2 ($TZH)"
snap tz
Q="8800:13:short"; END=9000; main
[ "$PW" = ab3dfh7y ] && ok=1 || ok=0
check "SCR==3 && ok" "password screen ($PW)"
snap passwd
Q="9200:13:short"; END=9400; main
kv get alarm tz tz
check "SCR==0" "back to the clock, tz in kv: $tz"
# a password 7 segments cannot show: in text
kv set esh telnet_pw Secret-Pass-0123456789
Q="9600:13:long 9800:13:short"; END=10000; main
check "SCR==3" "password screen again ($PW)"
snap passwd-text
Q="10200:13:short"; END=10400; main
# telnet: tz is read again at the next second, the other settings at
# the next minute (second 0 local: NOW = 2000 + 60000 k)
kv set alarm tz UTC-1; kv set alarm low 30
END=11500; main
[ "$TZ" = UTC-1 ] && ok=1 || ok=0
check "ok && TZH==1 && LOW==50" "tz read at the second ($TZ), low not yet ($LOW)"
Q="11700:12:short"; END=12000; main
check "LS==1 && D==5000" "low still 50 %"
END=62500; main
check "LOW==30 && LS==1 && D==3000" "low read at 06:46:00, applied while lit"
kv set alarm low 122us; Q="62700:12:short"; END=63000; main
check "LS==0 && D==0" "off"
# the alarm at 06:47:00 local comes 122 s after the start
END=121900; main
check "LS==0" "idle at 06:46:59"
snap clock-0646
check "OM==6*60+46" "clock redrawn per minute, colon per second"
n=$PN; END=122500; main
check "LS==2 && PN==n+1" "sunrise started at 06:47:00 ($LS), one pwm command"
[ "$LOW" = 122us ] && ok=1 || ok=0
check "ok" "low read again at 06:47:00 ($LOW)"
END=137100; main
check "LS==2 && D>2200 && D<2800" "half way"
END=152500; main
check "LS==3 && D==10000 && PN==n+1" "full, no more pwm commands"
Q="152700:12:short"; END=153000; main
check "LS==4" "button 1: next state, fading ($LS)"
END=168000; main
check "LS==4 && D>2200 && D<2800" "fading half way"
END=183500; main
check "LS==0 && D==0" "faded out"
# high 80 %, fade 10 s, read at 06:49:00: then button 1 long, a sunrise
kv set alarm high 80; kv set alarm fade 10000
Q="242300:12:long"; END=247400; main
check "LS==2 && D>1800 && D<2200" "high 80, fade 10 s: half way"
END=252900; main
check "LS==3 && D==8000" "high reached"
kv set alarm high 60; END=253500; main
check "LS==3 && D==8000" "high changed: not before the next minute"
END=302500; main
check "LS==3 && D==6000" "high changed while lit, at 06:50:00"
# stay 70 s, read at 06:51:00: the top (since 06:49:10) ends, fading out
kv set alarm stay 70000; END=362500; main
check "LS==4" "stay 70 s: fading out after 70 s at the top ($LS)"
END=373000; main
check "LS==0 && D==0" "faded out after stay"
kv set alarm stay 1800000
# an alarm set from telnet for 06:52: the alarm menu shows it at once
kv set alarm alarm $((6*60+52)); Q="373300:13:short"; END=373500; main
check "SCR==1 && AL==412" "alarm menu: telnet's 06:52 shown at once ($AL)"
snap alarm-from-telnet
# leaving without a change; read at 06:51:00, fires at 06:52:00
Q="373700:13:long"; END=421900; main
check "LS==0 && AL==412" "alarm from telnet read, idle at 06:51:59"
END=422500; main
check "LS==2" "alarm from telnet: sunrise at 06:52:00 ($LS)"
# button 1 during the sunrise: at the top at once, the fade stopped
Q="425000:12:short"; END=425300; main
check "LS==3 && D==6000 && PMS==0" "button 1 in the sunrise: high at once, fade cancelled"
# twice more: fading out, then off at once, that fade stopped too
Q="425500:12:short 430000:12:short"; END=430300; main
check "LS==0 && D==0 && PMS==0" "button 1 in the fade out: off at once, fade cancelled"
# button 2 held out of the alarm menu: its repeats redraw nothing (one
# redraw to open the menu, one to leave), button 1 held on the clock
# neither (one for its long press); main redraws once as it starts
NC=0; Q="430500:13:short 430700:13:long 430900:13:repeat 431100:13:repeat 431300:13:repeat"
Q="$Q 431700:12:long 431900:12:repeat 432100:12:repeat"; END=432200; main
check "SCR==0 && LS==2 && NC==4" "repeats ignored where they do nothing: $NC redraws"
# button 1 repeats in the time zone menu: long +1, two repeats +2
Q="432300:13:long 432500:12:long 432700:12:repeat 432900:12:repeat"; END=433000; main
check "SCR==2 && TZH==4" "button 1 repeats in a menu (UTC+$TZH)"
disp output close
echo "$FAILS failure(s)"
EOF
# the real autorun: ". alarm; exec main" runs the clock in its place
cp ../autorun out/
cat > out/boot <<'EOF'
source stubs
kv set esh telnet_pw ab3dfh7y
TZ=UTC-1
disp output png boot.png 128 32
# 06:45:00 local after 2 s
END=2500
true() {
 ((NOW<END)) && return 0
 ((SCR==0 && OM==6*60+45)) && echo "ok   autorun: the clock ran" || echo "FAIL autorun"
 disp output close
 return 1
}
exec autorun
echo "FAIL autorun: exec main returned"
EOF
cd out && ESPUX_KV=$PWD/kv "$ESH" test && rm -f kv && ESPUX_KV=$PWD/kv "$ESH" boot
