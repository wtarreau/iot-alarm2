#!/bin/sh
# The stack esh/alarm needs on each path, booted by "exec alarm" as autorun
# and "exec alarm &" do (the program in place of the shell's line), with
# esh's stack check on (build-esh.sh). "alarm" alone, from a line, costs
# a level more (~900 bytes): past the budget, hence "exec". On the 8266 each
# shell has CONFIG_ESH_STACK (10240) minus 4 kB for nesting: 6144 bytes.
# Each call level costs ~1.4 kB there, so the script must stay shallow.
# The board's own commands become ":" (builtins, as on the board: stub
# functions would add levels), and button presses are fed on every turn.
#   ESH=$PWD/esh/test/esh8266 sh esh/test/stack.sh [budget]
cd "$(dirname "$0")"
ESH=${ESH:-esh}
BUDGET=${1:-6144}
rm -rf out-stack; mkdir out-stack; cd out-stack
FAILS=0
# boot: BOOT="alarm" sh stack.sh shows what a level more costs
BOOT=${BOOT:-exec alarm}
measure() {
	sed -e 's/\bpwm /: /g; s/oled \(contrast \$CT \)\{0,1\}>\/dev\/null 2>&1/:/' \
	    -e 's/button add \$B1,\$B2/:/' \
	    -e "s/button wait \\\$B1,\\\$B2 100 && btn \\\$((PIN==B1?1:2)) \\\$EVENT/$1/" \
	    -e 's/while true; do/K=0; while ((K++<4)); do/' ../../alarm > alarm
	printf '%s\n' "$BOOT" > autorun
	lo=300 hi=20000
	while [ $((hi - lo)) -gt 50 ]; do
		m=$(((lo + hi) / 2)); rm -f kv
		if ESPUX_KV=$PWD/kv ESH_STACK_MAX=$m "$ESH" autorun 2>&1 | grep -q "too deep"
		then lo=$m; else hi=$m; fi
	done
	if [ $hi -le $BUDGET ]; then r="ok  "; else r="FAIL"; FAILS=$((FAILS + 1)); fi
	echo "$r $hi of $BUDGET bytes: $2 ($BOOT)"
}
P='((1)) \&\& btn'
measure ":" "the clock alone"
measure "$P 1 short; $P 1 long" "button 1 on the clock (lamp)"
measure "LS=3; $P 1 short" "button 1 full -> fade acknowledgement"
measure "LS=2; $P 1 long" "button 1 long during fade-in"
measure "LS=3; $P 1 long" "button 1 long while lit"
measure "$P 2 short; $P 1 short; $P 2 short" "alarm screen, set a digit"
measure "$P 2 long; $P 1 short; $P 2 long" "time zone screen, change, save"
measure "$P 2 long; $P 2 short; $P 2 short" "password screen and back"
echo "$FAILS failure(s)"
