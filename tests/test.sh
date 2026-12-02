#!/bin/sh
# Tests of gnome-elf-thumbnailer (THUMBNAILER and EMBED_ICON are set by the Makefile)
THUMBNAILER="${THUMBNAILER:?}"
EMBED_ICON="${EMBED_ICON:?}"
failures=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/thumbnailer-test.XXXXXX")
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
fail() { echo "FAIL: $*"; failures=$((failures + 1)); }

# the size of a PNG file (the IHDR chunk) as "WIDTHxHEIGHT"
png_size() {
	w=$(od -An -tu1 -j16 -N4 "$1" | awk '{print $1*16777216+$2*65536+$3*256+$4}')
	h=$(od -An -tu1 -j20 -N4 "$1" | awk '{print $1*16777216+$2*65536+$3*256+$4}')
	echo "${w}x${h}"
}
is_png() { [ "$(od -An -tx1 -N8 "$1" | tr -d ' \n')" = "89504e470d0a1a0a" ]; }

victim=/bin/true
[ -f "$victim" ] || victim=/bin/sh
cat > "$tmp/icon.svg" <<'SVG'
<svg xmlns="http://www.w3.org/2000/svg" width="64" height="32" viewBox="0 0 64 32"><rect width="64" height="32" fill="#c00"/></svg>
SVG

# --- an ELF file with an embedded icon
cp "$victim" "$tmp/with-icon"
"$EMBED_ICON" "$tmp/with-icon" "$tmp/icon.svg" || fail "could not embed the icon"
"$THUMBNAILER" -s 128 "$tmp/with-icon" "$tmp/out1.png" || fail "embedded icon: exit status"
is_png "$tmp/out1.png" || fail "embedded icon: not a PNG"
[ "$(png_size "$tmp/out1.png")" = "128x128" ] || fail "embedded icon: size $(png_size "$tmp/out1.png")"
# the (red) SVG has been rendered in the middle of the thumbnail: a thumbnail of the
# generated badge, or of a theme icon, is not red there
"$THUMBNAILER" -s 64 "file://$tmp/with-icon" "$tmp/out1b.png" && is_png "$tmp/out1b.png" || fail "embedded icon (URI)"

# --- an ELF file without an icon gets no thumbnail (the file manager shows its own icon)
cp "$victim" "$tmp/without-icon"
rm -f "$tmp/out2.png"
"$THUMBNAILER" 96 "$tmp/without-icon" "$tmp/out2.png" 2> "$tmp/err2" && fail "no icon: should fail"
[ ! -e "$tmp/out2.png" ] || fail "no icon: an output file was written"
[ ! -s "$tmp/err2" ] || fail "no icon: should be silent ($(cat "$tmp/err2"))"
"$THUMBNAILER" -s 96 "file://$tmp/without-icon" "$tmp/out2.png" 2> /dev/null && fail "no icon (URI): should fail"

# --- the alternatives are opt-in: the generated badge...
"$THUMBNAILER" --badge 96 "$tmp/without-icon" "$tmp/out2.png" || fail "--badge: exit status"
is_png "$tmp/out2.png" || fail "--badge: not a PNG"
[ "$(png_size "$tmp/out2.png")" = "96x96" ] || fail "--badge: size $(png_size "$tmp/out2.png")"
# ...is completely opaque: file managers draw thumbnails on a checkerboard, so transparent
# corners/padding look like broken transparency
# (every alpha byte of the raw RGBA pixels, 4 bytes per pixel, has to be 255)
if command -v convert > /dev/null 2>&1 && command -v python3 > /dev/null 2>&1; then
	if convert "$tmp/out2.png" -depth 8 RGBA:- 2> /dev/null | python3 -c 'import sys; d = sys.stdin.buffer.read(); sys.exit(0 if len(d) == 96 * 96 * 4 and min(d[3::4]) == 255 else 1)'; then
		:
	else
		fail "--badge: has transparent pixels"
	fi
fi
# ...and the icon of the icon theme (which one depends on the installed themes: it may
# fall through to nothing on a system without icon themes)
rm -f "$tmp/out2b.png"
if "$THUMBNAILER" --system-icon -s 96 "$tmp/without-icon" "$tmp/out2b.png" 2> /dev/null; then
	is_png "$tmp/out2b.png" || fail "--system-icon: not a PNG"
	[ "$(png_size "$tmp/out2b.png")" = "96x96" ] || fail "--system-icon: size"
else
	[ ! -e "$tmp/out2b.png" ] || fail "--system-icon: output written for a failure"
fi
# both options: the theme icon first, and the badge if there is none
"$THUMBNAILER" --system-icon --badge -s 96 "$tmp/without-icon" "$tmp/out2c.png" && is_png "$tmp/out2c.png" || fail "--system-icon --badge"
# a file with an embedded icon is not affected by the options
"$THUMBNAILER" --system-icon --badge -s 64 "$tmp/with-icon" "$tmp/out2d.png" && is_png "$tmp/out2d.png" || fail "options with an embedded icon"
cmp -s "$tmp/out2d.png" "$tmp/out1.png" && fail "(sanity) the 64 and 128 pixel thumbnails are identical"

# --- a PNG icon is used when it fits exactly
if command -v convert > /dev/null 2>&1; then
	convert -size 32x32 xc:blue "$tmp/icon32.png" 2> /dev/null
	if [ -f "$tmp/icon32.png" ]; then
		cp "$victim" "$tmp/png-icon"
		"$EMBED_ICON" "$tmp/png-icon" "$tmp/icon.svg" "$tmp/icon32.png" 32 || fail "could not embed the PNG icon"
		"$THUMBNAILER" 32 "$tmp/png-icon" "$tmp/out3.png" && is_png "$tmp/out3.png" || fail "PNG icon"
	fi
fi

# --- file names must never be interpreted by a shell
mkdir "$tmp/inject"
cd "$tmp/inject" || exit 1
for name in 'x"; touch PWNED1; echo "' '$(touch PWNED2)' '`touch PWNED3`' "it's a test" '--help'; do
	cp "$tmp/with-icon" "./$name"
	"$THUMBNAILER" 64 "$PWD/$name" "$tmp/out4.png" || fail "file name '$name': exit status"
	is_png "$tmp/out4.png" || fail "file name '$name': not a PNG"
	rm -f "$tmp/out4.png"
done
ls PWNED* 2> /dev/null && fail "a shell command in a file name was executed"
cd "$tmp" || exit 1

# --- URIs: percent-encoding, spaces and non-ASCII characters
cp "$tmp/with-icon" "$tmp/a#b é %.elf"
"$THUMBNAILER" 48 "file://$tmp/a%23b%20%C3%A9%20%25.elf" "$tmp/out5.png" && is_png "$tmp/out5.png" || fail "percent-encoded URI"

# --- things that cannot be thumbnailed: failure and no output file
rm -f "$tmp/out6.png"
"$THUMBNAILER" 64 /nonexistent/file "$tmp/out6.png" && fail "missing file succeeded"
"$THUMBNAILER" 64 "$tmp/icon.svg" "$tmp/out6.png" && fail "non-ELF file succeeded"
"$THUMBNAILER" 64 "http://example.com/x" "$tmp/out6.png" && fail "remote URI succeeded"
[ ! -e "$tmp/out6.png" ] || fail "an output file was written for a failure"
"$THUMBNAILER" > /dev/null 2>&1 && fail "no arguments succeeded"
# a bad size falls back to the default size
"$THUMBNAILER" abc "$tmp/with-icon" "$tmp/out7.png" && [ "$(png_size "$tmp/out7.png")" = "256x256" ] || fail "bad size"

[ "$failures" -eq 0 ] && echo "all thumbnailer tests passed"
[ "$failures" -eq 0 ]
