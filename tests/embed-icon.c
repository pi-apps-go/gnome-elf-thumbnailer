/* Test helper: embed an icon (and optionally a second one) into an ELF file.
 *   embed-icon ELF-FILE SVG-FILE [PNG-FILE PNG-SIZE]
 */
#include <stdio.h>
#include <stdlib.h>
#include <libr.h>
#include <libr-icons.h>

static int add(libr_file *h, libr_icontype_t type, unsigned int size, char *file, char *name)
{
	libr_icon *icon = libr_icon_newicon_byfile(type, size, file);
	int ok = icon != NULL && libr_icon_write(h, icon, name, LIBR_OVERWRITE);

	libr_icon_close(icon);
	if(!ok)
		fprintf(stderr, "failed to add %s: %s\n", file, libr_errmsg() ? libr_errmsg() : "?");
	return ok;
}

int main(int argc, char **argv)
{
	libr_file *h;
	int ok;

	if(argc != 3 && argc != 5)
		return 2;
	if((h = libr_open(argv[1], LIBR_READ_WRITE)) == NULL)
		return 1;
	ok = libr_icon_setuuid(h, "11111111-2222-3333-4444-555555555555") && add(h, LIBR_SVG, 0, argv[2], "icon.svg");
	if(ok && argc == 5)
		ok = add(h, LIBR_PNG, (unsigned int) atoi(argv[4]), argv[3], "icon.png");
	libr_close(h);
	return ok ? 0 : 1;
}
