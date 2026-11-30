# host test of the alarm logic, over espux's portable sources (compiled
# here rather than linking ../../../espux/libespux.a, which may be stale)
ESPUX  ?= ../../../espux
CFLAGS ?= -O2 -g -Wall -Wextra -Wno-sign-compare
SRC     = test_alarm.c ../main/alarm.c \
          $(ESPUX)/lib/seg7.c $(ESPUX)/lib/gfx_fb.c $(ESPUX)/lib/png.c \
          $(ESPUX)/lib/cp437.c $(ESPUX)/lib/font8x8.c $(ESPUX)/lib/font8x16.c \
          $(ESPUX)/lib/debounce.c $(ESPUX)/platform/unix/png_fd.c

run: test_alarm
	mkdir -p out
	./test_alarm

test_alarm: $(SRC) ../main/alarm.h
	$(CC) $(CFLAGS) -I../main -I$(ESPUX)/include -o $@ $(SRC) -lm

clean:
	rm -rf test_alarm out
