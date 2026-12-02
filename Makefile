# gnome-elf-thumbnailer
#
#   make [CFLAGS=...] [PKG_CONFIG=...]
#   make install [DESTDIR=...] [PREFIX=/usr] [BINDIR=$(PREFIX)/bin]
#   make check
#
# CC, CFLAGS, CPPFLAGS and LDFLAGS from the environment (for example from
# dpkg-buildflags or rpm) are used.

CC ?= cc
CFLAGS ?= -O2 -g
PKG_CONFIG ?= pkg-config
INSTALL ?= install

PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
THUMBNAILERDIR ?= $(DATADIR)/thumbnailers
MANDIR ?= $(DATADIR)/man

PKGS = cairo librsvg-2.0 >= 2.52 glib-2.0 gio-2.0 libelfres

TARGET = gnome-elf-thumbnailer
SOURCE = src/gnome-elf-thumbnailer.c
ENTRY = elf-thumbnailer.thumbnailer

override CFLAGS += -Wall -std=gnu99
override CPPFLAGS += $(shell $(PKG_CONFIG) --cflags "$(PKGS)")
override LDLIBS += $(shell $(PKG_CONFIG) --libs "$(PKGS)") -lm

.PHONY: all clean install uninstall check check-deps

all: $(TARGET) $(ENTRY)

$(TARGET): $(SOURCE)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

# The thumbnailer entry has to point to the place the program is installed in
$(ENTRY): src/$(ENTRY).in Makefile
	sed -e 's|@BINDIR@|$(BINDIR)|g' src/$(ENTRY).in > $@

clean:
	rm -f $(TARGET) $(ENTRY)
	$(MAKE) -C tests clean

install: all
	$(INSTALL) -d "$(DESTDIR)$(BINDIR)" "$(DESTDIR)$(THUMBNAILERDIR)" "$(DESTDIR)$(MANDIR)/man1"
	$(INSTALL) -m 755 $(TARGET) "$(DESTDIR)$(BINDIR)/$(TARGET)"
	$(INSTALL) -m 644 $(ENTRY) "$(DESTDIR)$(THUMBNAILERDIR)/$(ENTRY)"
	$(INSTALL) -m 644 $(TARGET).1 "$(DESTDIR)$(MANDIR)/man1/$(TARGET).1"

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/$(TARGET)"
	rm -f "$(DESTDIR)$(THUMBNAILERDIR)/$(ENTRY)"
	rm -f "$(DESTDIR)$(MANDIR)/man1/$(TARGET).1"

check: all
	$(MAKE) -C tests check THUMBNAILER="$(CURDIR)/$(TARGET)"

# Check dependencies
check-deps:
	@echo "Checking required packages..."
	@$(PKG_CONFIG) --exists "$(PKGS)" && echo "All required packages found" || \
		echo "Missing packages - on Debian/Ubuntu install: libcairo2-dev librsvg2-dev libglib2.0-dev libelfres-dev"
