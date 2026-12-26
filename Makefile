CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -fPIC
LDFLAGS ?= -shared -Wl,--version-script=steam_vr_warp_fix.map
LDLIBS ?= -ldl -lpthread

PREFIX ?= $(HOME)/.local
LIBDIR ?= $(PREFIX)/lib

all: steam_vr_warp_fix.so

steam_vr_warp_fix.so: steam_vr_warp_fix.c steam_vr_warp_fix.map
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ steam_vr_warp_fix.c $(LDLIBS)

install: steam_vr_warp_fix.so
	install -Dm755 steam_vr_warp_fix.so "$(LIBDIR)/steam_vr_warp_fix.so"

clean:
	rm -f steam_vr_warp_fix.so

.PHONY: all install clean
