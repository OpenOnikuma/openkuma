CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror
LDLIBS = -lm

SRC = ok_core.c ok_peq.c ok_peq_fx.c ok_peq_dsp.c ok_peq_f32.c ok_presets.c ok_dsp.c ok_fit.c ok_rcsp.c ok_app_rcsp.c ok_ota.c
OBJ = $(SRC:.c=.o)

all: oksim

oksim: $(OBJ) oksim.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

test: oksim
	./oksim

clean:
	rm -f $(OBJ) oksim.o oksim

.PHONY: all test clean
