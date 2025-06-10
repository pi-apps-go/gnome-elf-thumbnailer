CC = gcc
CFLAGS = -Wall -O2 -std=c99
PKGS = cairo librsvg-2.0 gdk-pixbuf-2.0 gtk+-3.0 glib-2.0

# Get compile and link flags from pkg-config
CFLAGS += $(shell pkg-config --cflags $(PKGS))
LDFLAGS = $(shell pkg-config --libs $(PKGS)) -lm

TARGET = gnome-elf-thumbnailer
SOURCE = src/gnome-elf-thumbnailer.c

BINDIR=$(DESTDIR)/usr/bin
THUMBNAILERDIR=$(DESTDIR)/usr/share/thumbnailers

.PHONY: all clean install

all: $(TARGET)

$(TARGET): $(SOURCE)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f $(TARGET)

install: $(TARGET)
	mkdir -p $(BINDIR)
	install -m 755 $(TARGET) $(BINDIR)/
	mkdir -p $(THUMBNAILERDIR)
	install -m 644 src/elf-thumbnailer.thumbnailer $(THUMBNAILERDIR)/

uninstall: 
	rm -f $(BINDIR)/gnome-elf-thumbnailer
	rm -f $(THUMBNAILERDIR)/elf-thumbnailer.thumbnailer

test: $(TARGET)
	./$(TARGET) -s 256 test_elf /tmp/test_thumbnail.png
	@echo "Test thumbnail created at /tmp/test_thumbnail.png"

# Check dependencies
check-deps:
	@echo "Checking required packages..."
	@pkg-config --exists $(PKGS) && echo "All required packages found" || echo "Missing packages - install with: sudo apt install libcairo2-dev librsvg2-dev libgdk-pixbuf2.0-dev - package names could be different on different distributions, double check." s
