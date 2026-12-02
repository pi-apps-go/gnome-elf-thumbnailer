/*
 * gnome-elf-thumbnailer - Thumbnails for ELF binaries
 *
 * Copyright (c) 2008-2011 Erich E. Hoover
 * Copyright (c) 2025-2026 matu6968
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 * The thumbnail of an ELF file is the icon that is embedded in the file (ELFIconSpec, read
 * with libelfres).  A file without an icon gets no thumbnail: the program fails (silently, with
 * exit status 1) and the file manager shows the normal icon of the file type, the same
 * as it does for any file that cannot be thumbnailed.  The alternatives are opt-in:
 *   --system-icon   the icon of the icon theme for executables / libraries,
 *   --badge         a generated badge that shows the type and the architecture of the file
 *                   (tried after --system-icon when both are given).
 *
 * About transparency: Nautilus draws every thumbnail on a checkerboard (with an outline), so
 * transparent parts of a thumbnail are shown as a checkerboard.  That is why the icon of the
 * icon theme is not used by default (the file manager shows the same icon itself, with the
 * correct transparency, dark mode and HiDPI scaling) and why the generated badge is completely
 * opaque.  Icons that are embedded in the file are used as they are.
 *
 * NOTE: The file names come from the file manager (they are not trustworthy), no
 * program is started and no shell is involved at any point.
 */

#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <math.h>
#include <glib.h>
#include <gio/gio.h>
#include <cairo.h>
#include <librsvg/rsvg.h>

#include <libr.h>
#include <libr-icons.h>

#define MAX_SIZE        2048
#define DEFAULT_SIZE    256
#define MAX_ICON_FILE   (16 * 1024 * 1024)

static gboolean debug_enabled;
#define debug(...) do { if(debug_enabled) fprintf(stderr, __VA_ARGS__); } while(0)

/**********************************************************************
 * ELF header
 **********************************************************************/

typedef struct {
	const char *kind;   /* "exe", "pie" or "lib" */
	const char *arch;   /* text for the badge */
} ElfInfo;

typedef struct {
	const unsigned char *data;
	size_t size;
	int is64;
	int big_endian;
} ElfImage;

static uint64_t elf_read(const ElfImage *e, size_t offset, int bytes)
{
	uint64_t v = 0;
	int i;

	if(offset > e->size || (size_t) bytes > e->size - offset)
		return 0;
	for(i = 0; i < bytes; i++)
	{
		unsigned char b = e->data[offset + (e->big_endian ? i : bytes - 1 - i)];

		v = (v << 8) | b;
	}
	return v;
}

#define ET_EXEC_      2
#define ET_DYN_       3
#define PT_DYNAMIC_   2
#define DT_NULL_      0
#define DT_FLAGS_1_   0x6ffffffbULL
#define DF_1_PIE_     0x08000000ULL

static const char *arch_name(unsigned int machine, int is64)
{
	switch(machine)
	{
		case 3:   return "x86";
		case 62:  return "x64";
		case 40:  return "ARM";
		case 183: return "ARM64";
		case 243: return is64 ? "RISC-V 64" : "RISC-V";
		case 20:  return "PPC";
		case 21:  return "PPC64";
		case 22:  return "s390x";
		case 8:   return "MIPS";
		case 258: return "LoongArch";
		case 42:  return "SH";
		case 43:  return "SPARC";
		case 2:   return "SPARC";
		case 50:  return "IA-64";
		default:  return "ELF";
	}
}

/*
 * Read the type and architecture from the ELF header (only the first part of the file is needed)
 */
static gboolean read_elf_info(const char *path, ElfInfo *info)
{
	unsigned char *buffer = NULL;
	size_t length = 0;
	ElfImage e;
	FILE *file;
	unsigned int type, machine;
	uint64_t phoff, phentsize, phnum;
	gboolean pie = FALSE;
	size_t i;

	info->kind = "exe";
	info->arch = "ELF";
	if((file = fopen(path, "rb")) == NULL)
		return FALSE;
	/* The program headers and the dynamic section are in the first part of the file in practice */
	buffer = g_malloc(256 * 1024);
	length = fread(buffer, 1, 256 * 1024, file);
	fclose(file);
	e.data = buffer;
	e.size = length;
	if(length < 52 || memcmp(buffer, "\177ELF", 4) != 0 || (buffer[4] != 1 && buffer[4] != 2) || (buffer[5] != 1 && buffer[5] != 2))
	{
		g_free(buffer);
		return FALSE;
	}
	e.is64 = (buffer[4] == 2);
	e.big_endian = (buffer[5] == 2);
	type = (unsigned int) elf_read(&e, 16, 2);
	machine = (unsigned int) elf_read(&e, 18, 2);
	info->arch = arch_name(machine, e.is64);
	if(type == ET_EXEC_)
	{
		info->kind = "exe";
		g_free(buffer);
		return TRUE;
	}
	info->kind = "lib";
	/* A shared object that is flagged as a position independent executable is a program */
	phoff = elf_read(&e, e.is64 ? 32 : 28, e.is64 ? 8 : 4);
	phentsize = elf_read(&e, e.is64 ? 54 : 42, 2);
	phnum = elf_read(&e, e.is64 ? 56 : 44, 2);
	for(i = 0; type == ET_DYN_ && i < phnum && i < 128 && phentsize >= (e.is64 ? 56u : 32u); i++)
	{
		size_t ph = (size_t) (phoff + i * phentsize);
		uint64_t offset, filesz, d;
		int word = e.is64 ? 8 : 4;

		if(elf_read(&e, ph, 4) != PT_DYNAMIC_)
			continue;
		offset = e.is64 ? elf_read(&e, ph + 8, 8) : elf_read(&e, ph + 4, 4);
		filesz = e.is64 ? elf_read(&e, ph + 32, 8) : elf_read(&e, ph + 16, 4);
		for(d = 0; d + 2 * word <= filesz && offset + d + 2 * word <= e.size; d += 2 * word)
		{
			uint64_t tag = elf_read(&e, (size_t) (offset + d), word);
			uint64_t val = elf_read(&e, (size_t) (offset + d + word), word);

			if(tag == DT_NULL_)
				break;
			if(tag == DT_FLAGS_1_ && (val & DF_1_PIE_))
				pie = TRUE;
		}
		break;
	}
	if(pie)
		info->kind = "pie";
	g_free(buffer);
	return TRUE;
}

/**********************************************************************
 * Rendering
 **********************************************************************/

static cairo_surface_t *new_surface(int size)
{
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);

	if(cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS)
	{
		cairo_surface_destroy(surface);
		return NULL;
	}
	return surface;
}

typedef struct {
	const guint8 *data;
	gsize size;
	gsize pos;
} MemoryReader;

static cairo_status_t read_png_from_memory(void *closure, unsigned char *out, unsigned int length)
{
	MemoryReader *reader = closure;

	if(reader->size - reader->pos < length)
		return CAIRO_STATUS_READ_ERROR;
	memcpy(out, reader->data + reader->pos, length);
	reader->pos += length;
	return CAIRO_STATUS_SUCCESS;
}

/*
 * Render an SVG document to a square surface (the aspect ratio is kept)
 */
static cairo_surface_t *render_svg(const guint8 *data, gsize length, int size)
{
	RsvgHandle *handle;
	cairo_surface_t *surface;
	cairo_t *cr;
	RsvgRectangle viewport;
	double width = size, height = size, scale;
	GError *error = NULL;
	gboolean ok;

	if((handle = rsvg_handle_new_from_data(data, length, &error)) == NULL)
	{
		debug("failed to parse the SVG: %s\n", error ? error->message : "unknown error");
		g_clear_error(&error);
		return NULL;
	}
	/* (an SVG without a usable size is stretched over the whole thumbnail) */
	if(!rsvg_handle_get_intrinsic_size_in_pixels(handle, &width, &height) || width <= 0 || height <= 0)
	{
		width = size;
		height = size;
	}
	scale = fmin(size / width, size / height);
	viewport.width = width * scale;
	viewport.height = height * scale;
	viewport.x = (size - viewport.width) / 2.0;
	viewport.y = (size - viewport.height) / 2.0;
	if((surface = new_surface(size)) == NULL)
	{
		g_object_unref(handle);
		return NULL;
	}
	cr = cairo_create(surface);
	ok = rsvg_handle_render_document(handle, cr, &viewport, &error);
	cairo_destroy(cr);
	g_object_unref(handle);
	if(!ok)
	{
		debug("failed to render the SVG: %s\n", error ? error->message : "unknown error");
		g_clear_error(&error);
		cairo_surface_destroy(surface);
		return NULL;
	}
	return surface;
}

/*
 * Scale a PNG image to a square surface (the aspect ratio is kept)
 */
static cairo_surface_t *render_png(const guint8 *data, gsize length, int size)
{
	MemoryReader reader = {data, length, 0};
	cairo_surface_t *image, *surface;
	cairo_t *cr;
	double width, height, scale;

	image = cairo_image_surface_create_from_png_stream(read_png_from_memory, &reader);
	if(cairo_surface_status(image) != CAIRO_STATUS_SUCCESS)
	{
		cairo_surface_destroy(image);
		return NULL;
	}
	width = cairo_image_surface_get_width(image);
	height = cairo_image_surface_get_height(image);
	if(width <= 0 || height <= 0 || (surface = new_surface(size)) == NULL)
	{
		cairo_surface_destroy(image);
		return NULL;
	}
	scale = fmin(size / width, size / height);
	cr = cairo_create(surface);
	cairo_translate(cr, (size - width * scale) / 2.0, (size - height * scale) / 2.0);
	cairo_scale(cr, scale, scale);
	cairo_set_source_surface(cr, image, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
	cairo_paint(cr);
	cairo_destroy(cr);
	cairo_surface_destroy(image);
	return surface;
}

/*
 * Render the data of an icon (PNG or SVG)
 */
static cairo_surface_t *render_icon_data(const guint8 *data, gsize length, int size)
{
	static const guint8 png_signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};

	if(length >= sizeof(png_signature) && memcmp(data, png_signature, sizeof(png_signature)) == 0)
		return render_png(data, length, size);
	return render_svg(data, length, size);
}

static cairo_surface_t *render_icon_file(const char *path, int size)
{
	cairo_surface_t *surface;
	GError *error = NULL;
	gchar *contents = NULL;
	gsize length = 0;

	if(!g_file_get_contents(path, &contents, &length, &error))
	{
		debug("failed to read %s: %s\n", path, error->message);
		g_clear_error(&error);
		return NULL;
	}
	if(length == 0 || length > MAX_ICON_FILE)
	{
		g_free(contents);
		return NULL;
	}
	surface = render_icon_data((const guint8 *) contents, length, size);
	g_free(contents);
	return surface;
}

/**********************************************************************
 * 1. The embedded icon
 **********************************************************************/

static cairo_surface_t *embedded_icon(const char *elf_path, int size)
{
	cairo_surface_t *surface = NULL;
	libr_file *handle;
	libr_icon *icon;
	size_t length = 0;
	char *data;

	if((handle = libr_open((char *) elf_path, LIBR_READ)) == NULL)
	{
		debug("libr_open failed: %s\n", libr_errmsg() ? libr_errmsg() : "unknown error");
		return NULL;
	}
	if((icon = libr_icon_geticon_bysize(handle, (unsigned int) size)) != NULL)
	{
		if((data = libr_icon_malloc(icon, &length)) != NULL)
		{
			if(length > 0 && length <= MAX_ICON_FILE)
				surface = render_icon_data((const guint8 *) data, length, size);
			free(data);
		}
		libr_icon_close(icon);
	}
	libr_close(handle);
	return surface;
}

/**********************************************************************
 * 2. The icon of the icon theme
 **********************************************************************/

static const char *desktop_environment(void)
{
	const char *desktop = g_getenv("XDG_CURRENT_DESKTOP");
	const char *session = g_getenv("DESKTOP_SESSION");

	if(desktop)
	{
		if(strstr(desktop, "KDE") || strstr(desktop, "Plasma")) return "KDE";
		if(strstr(desktop, "GNOME")) return "GNOME";
		if(strstr(desktop, "XFCE")) return "XFCE";
		if(strstr(desktop, "MATE")) return "MATE";
		if(strstr(desktop, "Unity")) return "Unity";
		if(strstr(desktop, "Cinnamon")) return "Cinnamon";
		if(strstr(desktop, "LXDE")) return "LXDE";
		if(strstr(desktop, "LXQt")) return "LXQt";
	}
	if(session)
	{
		if(strstr(session, "kde") || strstr(session, "plasma")) return "KDE";
		if(strstr(session, "gnome")) return "GNOME";
		if(strstr(session, "xfce")) return "XFCE";
		if(strstr(session, "mate")) return "MATE";
	}
	if(g_getenv("KDE_SESSION_VERSION"))
		return "KDE";
	return "Unknown";
}

/* The directories that contain icon themes (following the XDG base directory specification) */
static GPtrArray *icon_base_dirs(void)
{
	GPtrArray *dirs = g_ptr_array_new_with_free_func(g_free);
	const char *const *data_dirs = g_get_system_data_dirs();
	int i;

	g_ptr_array_add(dirs, g_build_filename(g_get_user_data_dir(), "icons", NULL));
	g_ptr_array_add(dirs, g_build_filename(g_get_home_dir(), ".icons", NULL));
	for(i = 0; data_dirs[i] != NULL; i++)
		g_ptr_array_add(dirs, g_build_filename(data_dirs[i], "icons", NULL));
	return dirs;
}

/* The themes to look in: the ones that fit the desktop first */
static GPtrArray *icon_themes(void)
{
	GPtrArray *themes = g_ptr_array_new();
	const char *de = desktop_environment();
	static const char *const kde[] = {"breeze", "breeze-dark", "oxygen", "Papirus", "Papirus-Dark", NULL};
	static const char *const gnome[] = {"Yaru", "Adwaita", "gnome", NULL};
	static const char *const xfce[] = {"elementary-xfce", "Tango", NULL};
	static const char *const mate[] = {"mate", "gnome", NULL};
	static const char *const cinnamon[] = {"Mint-X", "Mint-Y", "gnome", NULL};
	static const char *const lxde[] = {"Lubuntu", "oxygen", NULL};
	static const char *const common[] = {"Yaru", "Adwaita", "breeze", "oxygen", "Papirus", "hicolor", "gnome", NULL};
	const char *const *lists[] = {NULL, common, NULL};
	const char *const *specific = NULL;
	int l, i;

	if(strcmp(de, "KDE") == 0) specific = kde;
	else if(strcmp(de, "GNOME") == 0 || strcmp(de, "Unity") == 0) specific = gnome;
	else if(strcmp(de, "XFCE") == 0) specific = xfce;
	else if(strcmp(de, "MATE") == 0) specific = mate;
	else if(strcmp(de, "Cinnamon") == 0) specific = cinnamon;
	else if(strcmp(de, "LXDE") == 0 || strcmp(de, "LXQt") == 0) specific = lxde;
	lists[0] = specific;
	for(l = 0; l < 2; l++)
	{
		for(i = 0; lists[l] != NULL && lists[l][i] != NULL; i++)
		{
			guint k;
			gboolean known = FALSE;

			for(k = 0; k < themes->len; k++)
				if(strcmp(g_ptr_array_index(themes, k), lists[l][i]) == 0)
					known = TRUE;
			if(!known)
				g_ptr_array_add(themes, (gpointer) lists[l][i]);
		}
	}
	return themes;
}

/* Find the file of an icon in the icon themes */
static char *find_system_icon(const char *icon_name, int size)
{
	static const char *const extensions[] = {"png", "svg", NULL};
	static const char *const contexts[] = {"mimetypes", "apps", NULL};
	const int sizes[] = {size, 256, 128, 96, 64, 48, 32, 22, 16, 0};
	GPtrArray *bases = icon_base_dirs(), *themes = icon_themes();
	char *found = NULL;
	guint b, t;
	int s, c, e;

	for(t = 0; t < themes->len && !found; t++)
	{
		const char *theme = g_ptr_array_index(themes, t);

		for(b = 0; b < bases->len && !found; b++)
		{
			const char *base = g_ptr_array_index(bases, b);

			for(s = 0; sizes[s] > 0 && !found; s++)
			{
				for(c = 0; contexts[c] && !found; c++)
				{
					for(e = 0; extensions[e] && !found; e++)
					{
						char *file = g_strdup_printf("%s/%s/%dx%d/%s/%s.%s", base, theme, sizes[s], sizes[s], contexts[c], icon_name, extensions[e]);

						if(g_file_test(file, G_FILE_TEST_IS_REGULAR))
							found = file;
						else
							g_free(file);
					}
				}
			}
			for(c = 0; contexts[c] && !found; c++)
			{
				char *file = g_strdup_printf("%s/%s/scalable/%s/%s.svg", base, theme, contexts[c], icon_name);

				if(g_file_test(file, G_FILE_TEST_IS_REGULAR))
					found = file;
				else
					g_free(file);
			}
		}
	}
	/* Icons that are not in a theme */
	for(b = 0; b < bases->len && !found; b++)
	{
		char *icons_parent = g_path_get_dirname(g_ptr_array_index(bases, b));
		char *pixmaps = g_build_filename(icons_parent, "pixmaps", NULL);

		g_free(icons_parent);
		for(e = 0; extensions[e] && !found; e++)
		{
			char *file = g_strdup_printf("%s/%s.%s", pixmaps, icon_name, extensions[e]);

			if(g_file_test(file, G_FILE_TEST_IS_REGULAR))
				found = file;
			else
				g_free(file);
		}
		g_free(pixmaps);
	}
	g_ptr_array_free(bases, TRUE);
	g_ptr_array_free(themes, TRUE);
	return found;
}

static cairo_surface_t *system_icon(const ElfInfo *info, int size)
{
	static const char *const lib_icons[] = {
		"application-x-sharedlib", "application-x-library", "mimetypes-application-x-sharedlib",
		"package-x-generic", "application-x-executable", "exec", "binary", NULL
	};
	static const char *const exe_icons[] = {
		"application-x-executable", "application-x-ms-dos-executable", "mimetypes-application-x-executable",
		"exec", "binary", "application-x-ms-dos-exe", "system-run", "utilities-terminal", "run", NULL
	};
	const char *const *names = (strcmp(info->kind, "lib") == 0) ? lib_icons : exe_icons;
	int i;

	for(i = 0; names[i] != NULL; i++)
	{
		char *file = find_system_icon(names[i], size);
		cairo_surface_t *surface;

		if(file == NULL)
			continue;
		debug("found system icon: %s\n", file);
		surface = render_icon_file(file, size);
		g_free(file);
		if(surface != NULL)
			return surface;
	}
	return NULL;
}

/**********************************************************************
 * 3. The generated badge
 **********************************************************************/

static cairo_surface_t *fallback_badge(const ElfInfo *info, int size)
{
	cairo_surface_t *surface = new_surface(size);
	cairo_text_extents_t extents;
	cairo_pattern_t *gradient;
	const char *text;
	double r, g, b;
	cairo_t *cr;

	if(surface == NULL)
		return NULL;
	if(strcmp(info->kind, "lib") == 0)
	{
		r = 0.482; g = 0.408; b = 0.933; /* purple #7b68ee */
		text = "LIB";
	}
	else if(strcmp(info->kind, "pie") == 0)
	{
		r = 1.0; g = 0.42; b = 0.208; /* orange #ff6b35 */
		text = "PIE";
	}
	else
	{
		r = 0.291; g = 0.565; b = 0.886; /* blue #4a90e2 */
		text = "EXE";
	}
	cr = cairo_create(surface);
	/* gradient background in a rounded rectangle */
	gradient = cairo_pattern_create_linear(0, 0, size, size);
	cairo_pattern_add_color_stop_rgba(gradient, 0, r, g, b, 1.0);
	cairo_pattern_add_color_stop_rgba(gradient, 1, r * 0.7, g * 0.7, b * 0.7, 1.0);
	/* (the whole surface is painted: no transparent pixels, see the top of this file) */
	cairo_rectangle(cr, 0, 0, size, size);
	cairo_set_source(cr, gradient);
	cairo_fill(cr);
	/* a subtle inner border */
	cairo_rectangle(cr, 0.5, 0.5, size - 1.0, size - 1.0);
	cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.3);
	cairo_set_line_width(cr, 1.0);
	cairo_stroke(cr);
	/* the type */
	cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
	cairo_set_font_size(cr, size / 5.0);
	cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);
	cairo_text_extents(cr, text, &extents);
	cairo_move_to(cr, (size - extents.width) / 2.0 - extents.x_bearing,
		(size - extents.height) / 2.0 - extents.y_bearing - size / 16.0);
	cairo_show_text(cr, text);
	/* the architecture */
	cairo_set_font_size(cr, size / 12.0);
	cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.8);
	cairo_text_extents(cr, info->arch, &extents);
	cairo_move_to(cr, (size - extents.width) / 2.0 - extents.x_bearing, size * 0.75 - extents.y_bearing);
	cairo_show_text(cr, info->arch);
	cairo_pattern_destroy(gradient);
	cairo_destroy(cr);
	return surface;
}

/**********************************************************************
 * main
 **********************************************************************/

/*
 * The file to process, from the URI (or path) that the file manager passed in
 * (returned string is allocated)
 */
static char *input_path_from_uri(const char *input)
{
	char *path;

	if(g_uri_parse_scheme(input) != NULL)
	{
		GFile *file = g_file_new_for_uri(input);

		path = g_file_get_path(file);
		g_object_unref(file);
		return path; /* NULL for files that are not local */
	}
	return g_strdup(input);
}

int main(int argc, char *argv[])
{
	const char *size_arg, *input_uri, *output_path;
	gboolean use_system_icon = FALSE, use_badge = FALSE;
	cairo_surface_t *surface;
	struct stat file_stat;
	ElfInfo info;
	char *input_path;
	int size = DEFAULT_SIZE, status = 1;

	/* Options (they have to come first) */
	while(argc > 1 && argv[1][0] == '-' && argv[1][1] == '-')
	{
		if(strcmp(argv[1], "--system-icon") == 0)
			use_system_icon = TRUE;
		else if(strcmp(argv[1], "--badge") == 0)
			use_badge = TRUE;
		else
			break;
		argc--;
		argv++;
	}
	/* Parse arguments: -s SIZE URI OUTPUT or SIZE URI OUTPUT */
	if(argc == 5 && strcmp(argv[1], "-s") == 0)
	{
		size_arg = argv[2];
		input_uri = argv[3];
		output_path = argv[4];
	}
	else if(argc == 4)
	{
		size_arg = argv[1];
		input_uri = argv[2];
		output_path = argv[3];
	}
	else
	{
		fprintf(stderr, "Usage: %s [--system-icon] [--badge] [-s] SIZE URI OUTPUT_FILE\n", argv[0]);
		return 1;
	}
	debug_enabled = (g_getenv("ELFICON_DEBUG") != NULL);

	/* The size (a bad value results in the default) */
	{
		char *end = NULL;
		long value = strtol(size_arg, &end, 10);

		if(end != size_arg && *end == '\0' && value > 0 && value <= MAX_SIZE)
			size = (int) value;
	}

	if((input_path = input_path_from_uri(input_uri)) == NULL)
	{
		fprintf(stderr, "%s: not a local file\n", input_uri);
		return 1;
	}
	if(stat(input_path, &file_stat) != 0 || !S_ISREG(file_stat.st_mode))
	{
		fprintf(stderr, "%s: not a regular file\n", input_path);
		g_free(input_path);
		return 1;
	}
	if(!read_elf_info(input_path, &info))
	{
		fprintf(stderr, "%s: not an ELF file\n", input_path);
		g_free(input_path);
		return 1;
	}
	debug("Processing: %s (type %s, architecture %s, desktop %s)\n", input_path, info.kind, info.arch, desktop_environment());

	if((surface = embedded_icon(input_path, size)) != NULL)
		debug("Success: used the embedded icon\n");
	else if(use_system_icon && (surface = system_icon(&info, size)) != NULL)
		debug("Success: used the system icon\n");
	else if(use_badge && (surface = fallback_badge(&info, size)) != NULL)
		debug("Success: used the generated badge\n");
	else
		debug("no embedded icon: no thumbnail (the file manager shows its own icon)\n");

	if(surface != NULL)
	{
		if(cairo_surface_write_to_png(surface, output_path) == CAIRO_STATUS_SUCCESS)
			status = 0;
		else
			fprintf(stderr, "%s: failed to write the thumbnail\n", output_path);
		cairo_surface_destroy(surface);
	}
	g_free(input_path);
	return status;
}
