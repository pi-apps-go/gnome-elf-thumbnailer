# gnome-elf-thumbnailer - thumbnails for ELF binaries

A [thumbnailer](https://specifications.freedesktop.org/thumbnail-spec/) (used
by GNOME Files/Nautilus and other file managers) for executables and shared
libraries.  The thumbnail of an ELF file is the icon that is embedded in the file
([ELFIconSpec](https://wiki.ubuntu.com/ELFIconSpec); `elfres`/`elficon` can embed
one), read with libelfres.

**A file without an embedded icon gets no thumbnail**: the program fails
silently (exit status 1, nothing is written) and the file manager shows the
normal icon of the file type, as it does for any file that cannot be
thumbnailed.  This is also what Windows does for programs without an icon.
The file manager does that better than a thumbnail can: Nautilus draws every
thumbnail on a checkerboard with an outline, so a thumbnail with transparent
parts (like a theme icon, which has transparent padding and rounded corners)
looks as if transparency was broken.

The alternatives are opt-in (copy `elf-thumbnailer.thumbnailer` to
`~/.local/share/thumbnailers/` and add the options to `Exec`):

* `--system-icon`: the icon of the icon theme for executables / libraries,
* `--badge`: a generated, completely opaque badge with the type (`EXE`, `PIE`,
  `LIB`) and the architecture (tried after `--system-icon` if both are given).

Icons embedded in the file are used as they are, so their transparent parts are
shown as a checkerboard by Nautilus.

This is a rewrite in C of the original thumbnailer: no other program is
started (the file name is never handed to a shell), the ELF header is read
directly, and the GTK dependency is gone.

## Building

libelfres is required (`libelfres-dev`), as well as cairo, librsvg (2.52 or newer) and GLib.

```sh
sudo apt-get install build-essential pkgconf libelfres-dev libcairo2-dev librsvg2-dev libglib2.0-dev
make
make check
sudo make install               # PREFIX=/usr by default, DESTDIR and BINDIR are supported
```

It installs `gnome-elf-thumbnailer` and the entry `elf-thumbnailer.thumbnailer`
(in `$(PREFIX)/share/thumbnailers`).  Remove the thumbnail cache to see the
new thumbnails: `rm -rf ~/.cache/thumbnails`.

## Usage

```sh
gnome-elf-thumbnailer [--system-icon] [--badge] [-s] SIZE URI-OR-PATH OUTPUT.png
```

Set `ELFICON_DEBUG=1` to see which source was used (or why there is no thumbnail).

## Building the Debian package

```sh
sudo apt-get install build-essential debhelper dpkg-dev pkgconf libelfres-dev libcairo2-dev librsvg2-dev libglib2.0-dev
dpkg-buildpackage -us -uc -b      # the .deb is written to the parent directory
```

(libelfres comes from the `libr` source package.)

## License

MIT/X/Expat, see `COPYING`.
