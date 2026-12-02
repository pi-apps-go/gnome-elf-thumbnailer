PKG_CONFIG ?= pkg-config
CC ?= cc
CFLAGS ?= -O2 -g
THUMBNAILER ?= ../gnome-elf-thumbnailer

.PHONY: check clean

embed-icon: embed-icon.c
	$(CC) $(shell $(PKG_CONFIG) --cflags libelfres) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(shell $(PKG_CONFIG) --libs libelfres)

check: embed-icon
	THUMBNAILER="$(THUMBNAILER)" EMBED_ICON="$(CURDIR)/embed-icon" sh $(CURDIR)/test.sh

clean:
	rm -f embed-icon
