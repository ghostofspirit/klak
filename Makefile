CC ?= cc
PKGS = gtk4 gio-2.0 gio-unix-2.0 libpulse-simple
CFLAGS += -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter $(shell pkg-config --cflags $(PKGS))
LDLIBS += $(shell pkg-config --libs $(PKGS)) -lm
PREFIX ?= $(HOME)/.local

.PHONY: all clean install-user
all: klak

klak: klak.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

install-user: klak
	install -Dm755 klak "$(PREFIX)/bin/klak"
	install -d "$(PREFIX)/share/klak/themes"
	cp -r themes/. "$(PREFIX)/share/klak/themes/"
	install -Dm644 klak.desktop "$(PREFIX)/share/applications/klak.desktop"
	install -Dm644 LICENSE "$(PREFIX)/share/licenses/klak/LICENSE"
	install -Dm644 SOURCES.md "$(PREFIX)/share/doc/klak/SOURCES.md"

clean:
	rm -f klak
