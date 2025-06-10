#define _GNU_SOURCE  // For mkstemps() and other GNU extensions
#define _USE_MATH_DEFINES  // For M_PI constant

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <math.h>
#include <glib.h>
#include <gio/gio.h>
#include <cairo.h>
#include <librsvg/rsvg.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtk/gtk.h>

#define MAX_PATH 1024
#define TEMP_SVG_TEMPLATE "/tmp/elficon-XXXXXX.svg"

// Function prototypes
static gboolean extract_embedded_icon(const char *elf_path, int size, const char *output_path);
static gboolean convert_svg_to_png(const char *svg_path, const char *png_path, int size);
static gboolean create_fallback_thumbnail(const char *elf_path, const char *output_path, int size);
static gboolean create_system_icon_fallback(const char *elf_path, const char *output_path, int size);
static char* find_system_icon(const char *icon_name, int size);
static char* get_current_desktop_environment(void);
static const char* get_elf_type(const char *elf_path);
static const char* get_elf_arch(const char *elf_path);

int main(int argc, char *argv[]) {
    const char *size_str = NULL;
    const char *input_uri = NULL; 
    const char *output_path = NULL;
    int size = 256;
    
    // Parse arguments: -s SIZE URI OUTPUT or SIZE URI OUTPUT
    if (argc == 5 && strcmp(argv[1], "-s") == 0) {
        size_str = argv[2];
        input_uri = argv[3];
        output_path = argv[4];
    } else if (argc == 4) {
        size_str = argv[1];
        input_uri = argv[2];
        output_path = argv[3];
    } else {
        fprintf(stderr, "Usage: %s [-s] SIZE URI OUTPUT_FILE\n", argv[0]);
        return 1;
    }
    
    // Parse size
    size = atoi(size_str);
    if (size <= 0 || size > 2048) {
        size = 256; // Default fallback
    }
    
    // Convert URI to local path
    char input_path[MAX_PATH];
    if (strncmp(input_uri, "file://", 7) == 0) {
        strncpy(input_path, input_uri + 7, MAX_PATH - 1);
        input_path[MAX_PATH - 1] = '\0';
        
        // Simple URL decode for spaces
        char *src = input_path, *dst = input_path;
        while (*src) {
            if (strncmp(src, "%20", 3) == 0) {
                *dst++ = ' ';
                src += 3;
            } else {
                *dst++ = *src++;
            }
        }
        *dst = '\0';
    } else {
        strncpy(input_path, input_uri, MAX_PATH - 1);
        input_path[MAX_PATH - 1] = '\0';
    }
    
    // Check if input file exists
    struct stat st;
    if (stat(input_path, &st) != 0) {
        return 1;
    }
    
    // Initialize GTK (without creating a display connection)
    gtk_init_check(&argc, &argv);
    
    // Debug: show detected desktop environment if ELFICON_DEBUG is set
    if (getenv("ELFICON_DEBUG")) {
        fprintf(stderr, "Detected desktop environment: %s\n", get_current_desktop_environment());
        fprintf(stderr, "Processing: %s (ELF type: %s)\n", input_path, get_elf_type(input_path));
    }
    
    // Try to extract embedded icon first
    if (extract_embedded_icon(input_path, size, output_path)) {
        if (getenv("ELFICON_DEBUG")) {
            fprintf(stderr, "Success: Used embedded icon\n");
        }
        return 0; // Success
    }
    
    // Try system icon fallback
    if (create_system_icon_fallback(input_path, output_path, size)) {
        if (getenv("ELFICON_DEBUG")) {
            fprintf(stderr, "Success: Used system icon\n");
        }
        return 0; // Success
    }
    
    // Final fallback: create informative thumbnail
    if (create_fallback_thumbnail(input_path, output_path, size)) {
        if (getenv("ELFICON_DEBUG")) {
            fprintf(stderr, "Success: Used custom gradient thumbnail\n");
        }
        return 0; // Success
    }
    
    return 1; // Failure
}

static gboolean extract_embedded_icon(const char *elf_path, int size, const char *output_path) {
    char temp_svg_path[MAX_PATH];
    char command[MAX_PATH * 2];
    int fd;
    
    // Create temporary SVG file
    strcpy(temp_svg_path, TEMP_SVG_TEMPLATE);
    fd = mkstemps(temp_svg_path, 4); // 4 = length of ".svg"
    if (fd == -1) {
        return FALSE;
    }
    close(fd);
    
    // Try to extract icon using elficon
    snprintf(command, sizeof(command), "elficon -f \"%s\" \"%d\" \"%s\" 2>/dev/null", 
             elf_path, size, temp_svg_path);
    
    int result = system(command);
    if (result != 0) {
        unlink(temp_svg_path);
        return FALSE;
    }
    
    // Check if SVG file was created and has content
    struct stat st;
    if (stat(temp_svg_path, &st) != 0 || st.st_size == 0) {
        unlink(temp_svg_path);
        return FALSE;
    }
    
    // Convert SVG to PNG
    gboolean success = convert_svg_to_png(temp_svg_path, output_path, size);
    
    // Clean up temporary file
    unlink(temp_svg_path);
    
    return success;
}

static gboolean convert_svg_to_png(const char *svg_path, const char *png_path, int size) {
    GError *error = NULL;
    RsvgHandle *handle = NULL;
    cairo_surface_t *surface = NULL;
    cairo_t *cr = NULL;
    RsvgDimensionData dimensions;
    gboolean success = FALSE;
    
    // Load SVG file
    handle = rsvg_handle_new_from_file(svg_path, &error);
    if (!handle) {
        if (error) {
            g_error_free(error);
        }
        return FALSE;
    }
    
    // Get SVG dimensions
    rsvg_handle_get_dimensions(handle, &dimensions);
    
    // Create Cairo surface and context
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        goto cleanup;
    }
    
    cr = cairo_create(surface);
    if (cairo_status(cr) != CAIRO_STATUS_SUCCESS) {
        goto cleanup;
    }
    
    // Calculate scaling to fit the icon within the requested size
    double scale_x = (double)size / dimensions.width;
    double scale_y = (double)size / dimensions.height;
    double scale = (scale_x < scale_y) ? scale_x : scale_y;
    
    // Center the icon
    double offset_x = (size - dimensions.width * scale) / 2.0;
    double offset_y = (size - dimensions.height * scale) / 2.0;
    
    // Apply transformations
    cairo_translate(cr, offset_x, offset_y);
    cairo_scale(cr, scale, scale);
    
    // Render SVG to Cairo context
    if (!rsvg_handle_render_cairo(handle, cr)) {
        goto cleanup;
    }
    
    // Write PNG file
    if (cairo_surface_write_to_png(surface, png_path) == CAIRO_STATUS_SUCCESS) {
        success = TRUE;
    }
    
cleanup:
    if (cr) cairo_destroy(cr);
    if (surface) cairo_surface_destroy(surface);
    if (handle) g_object_unref(handle);
    
    return success;
}

static gboolean create_fallback_thumbnail(const char *elf_path, const char *output_path, int size) {
    cairo_surface_t *surface = NULL;
    cairo_t *cr = NULL;
    gboolean success = FALSE;
    
    const char *type = get_elf_type(elf_path);
    const char *arch = get_elf_arch(elf_path);
    
    // Choose colors and text based on ELF type
    double r, g, b;
    const char *icon_text;
    
    if (strcmp(type, "lib") == 0) {
        r = 0.482; g = 0.408; b = 0.933; // Purple #7b68ee
        icon_text = "LIB";
    } else if (strcmp(type, "pie") == 0) {
        r = 1.0; g = 0.42; b = 0.208; // Orange #ff6b35
        icon_text = "PIE";
    } else {
        r = 0.291; g = 0.565; b = 0.886; // Blue #4a90e2
        icon_text = "EXE";
    }
    
    // Create Cairo surface and context
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        return FALSE;
    }
    
    cr = cairo_create(surface);
    if (cairo_status(cr) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return FALSE;
    }
    
    // Create gradient background
    cairo_pattern_t *gradient = cairo_pattern_create_linear(0, 0, size, size);
    cairo_pattern_add_color_stop_rgba(gradient, 0, r, g, b, 1.0);
    cairo_pattern_add_color_stop_rgba(gradient, 1, r * 0.7, g * 0.7, b * 0.7, 1.0);
    
    // Draw rounded rectangle background
    double radius = size * 0.08;
    cairo_arc(cr, radius, radius, radius, M_PI, 3 * M_PI / 2);
    cairo_arc(cr, size - radius, radius, radius, 3 * M_PI / 2, 0);
    cairo_arc(cr, size - radius, size - radius, radius, 0, M_PI / 2);
    cairo_arc(cr, radius, size - radius, radius, M_PI / 2, M_PI);
    cairo_close_path(cr);
    
    cairo_set_source(cr, gradient);
    cairo_fill_preserve(cr);
    
    // Add subtle border
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.3);
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);
    
    // Draw main text
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, size / 5.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);
    
    cairo_text_extents_t text_extents;
    cairo_text_extents(cr, icon_text, &text_extents);
    
    double text_x = (size - text_extents.width) / 2.0 - text_extents.x_bearing;
    double text_y = (size - text_extents.height) / 2.0 - text_extents.y_bearing - size / 16.0;
    
    cairo_move_to(cr, text_x, text_y);
    cairo_show_text(cr, icon_text);
    
    // Draw architecture text
    cairo_set_font_size(cr, size / 12.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.8);
    
    cairo_text_extents(cr, arch, &text_extents);
    text_x = (size - text_extents.width) / 2.0 - text_extents.x_bearing;
    text_y = size * 0.75 - text_extents.y_bearing;
    
    cairo_move_to(cr, text_x, text_y);
    cairo_show_text(cr, arch);
    
    // Write PNG file
    if (cairo_surface_write_to_png(surface, output_path) == CAIRO_STATUS_SUCCESS) {
        success = TRUE;
    }
    
    // Cleanup
    cairo_pattern_destroy(gradient);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    
    return success;
}

static const char* get_elf_type(const char *elf_path) {
    static char result[16] = "exe";
    char command[MAX_PATH + 32];
    FILE *fp;
    char buffer[256];
    
    snprintf(command, sizeof(command), "file \"%s\" 2>/dev/null", elf_path);
    fp = popen(command, "r");
    if (!fp) return result;
    
    if (fgets(buffer, sizeof(buffer), fp)) {
        if (strstr(buffer, "shared object")) {
            strcpy(result, "lib");
        } else if (strstr(buffer, "pie executable")) {
            strcpy(result, "pie");
        } else {
            strcpy(result, "exe");
        }
    }
    
    pclose(fp);
    return result;
}

static char* get_current_desktop_environment() {
    const char* desktop = getenv("XDG_CURRENT_DESKTOP");
    const char* session = getenv("DESKTOP_SESSION");
    const char* kde_session = getenv("KDE_SESSION_VERSION");
    
    if (desktop) {
        if (strstr(desktop, "KDE") || strstr(desktop, "Plasma")) return "KDE";
        if (strstr(desktop, "GNOME")) return "GNOME";
        if (strstr(desktop, "XFCE")) return "XFCE";
        if (strstr(desktop, "MATE")) return "MATE";
        if (strstr(desktop, "Unity")) return "Unity";
        if (strstr(desktop, "Cinnamon")) return "Cinnamon";
        if (strstr(desktop, "LXDE")) return "LXDE";
        if (strstr(desktop, "LXQt")) return "LXQt";
    }
    
    if (session) {
        if (strstr(session, "kde") || strstr(session, "plasma")) return "KDE";
        if (strstr(session, "gnome")) return "GNOME";
        if (strstr(session, "xfce")) return "XFCE";
        if (strstr(session, "mate")) return "MATE";
    }
    
    if (kde_session) return "KDE";
    
    return "Unknown";
}

static char* find_system_icon(const char *icon_name, int size) {
    const char* de = get_current_desktop_environment();
    
    // Build theme directory list based on desktop environment
    const char* theme_dirs[20]; // Increased size for more themes
    int theme_count = 0;
    
    // Desktop-specific themes first
    if (strcmp(de, "KDE") == 0) {
        theme_dirs[theme_count++] = "/usr/share/icons/breeze";
        theme_dirs[theme_count++] = "/usr/share/icons/breeze-dark";
        theme_dirs[theme_count++] = "/usr/share/icons/oxygen";
        theme_dirs[theme_count++] = "/usr/share/icons/Papirus";
        theme_dirs[theme_count++] = "/usr/share/icons/Papirus-Dark";
    } else if (strcmp(de, "GNOME") == 0 || strcmp(de, "Unity") == 0) {
        theme_dirs[theme_count++] = "/usr/share/icons/Yaru";
        theme_dirs[theme_count++] = "/usr/share/icons/Adwaita";
        theme_dirs[theme_count++] = "/usr/share/icons/gnome";
    } else if (strcmp(de, "XFCE") == 0) {
        theme_dirs[theme_count++] = "/usr/share/icons/elementary-xfce";
        theme_dirs[theme_count++] = "/usr/share/icons/Tango";
    } else if (strcmp(de, "MATE") == 0) {
        theme_dirs[theme_count++] = "/usr/share/icons/mate";
        theme_dirs[theme_count++] = "/usr/share/icons/gnome";
    } else if (strcmp(de, "Cinnamon") == 0) {
        theme_dirs[theme_count++] = "/usr/share/icons/Mint-X";
        theme_dirs[theme_count++] = "/usr/share/icons/Mint-Y";
        theme_dirs[theme_count++] = "/usr/share/icons/gnome";
    } else if (strcmp(de, "LXDE") == 0 || strcmp(de, "LXQt") == 0) {
        theme_dirs[theme_count++] = "/usr/share/icons/Lubuntu";
        theme_dirs[theme_count++] = "/usr/share/icons/oxygen";
    }
    
    // Common fallback themes (in priority order)
    theme_dirs[theme_count++] = "/usr/share/icons/Yaru";
    theme_dirs[theme_count++] = "/usr/share/icons/Adwaita";
    theme_dirs[theme_count++] = "/usr/share/icons/breeze";
    theme_dirs[theme_count++] = "/usr/share/icons/oxygen";
    theme_dirs[theme_count++] = "/usr/share/icons/Papirus";
    theme_dirs[theme_count++] = "/usr/share/icons/hicolor";
    theme_dirs[theme_count++] = "/usr/share/icons/gnome";
    theme_dirs[theme_count++] = "/usr/share/pixmaps";
    theme_dirs[theme_count] = NULL;
    
    // Size directories to try (in order of preference)
    const int sizes[] = {size, 256, 128, 96, 64, 48, 32, 22, 16, 0};
    
    // File extensions to try
    const char* extensions[] = {"png", "svg", "xpm", NULL};
    
    static char icon_path[MAX_PATH];
    
    for (int t = 0; t < theme_count; t++) {
        for (int s = 0; sizes[s] > 0; s++) {
            for (int e = 0; extensions[e]; e++) {
                // Try mimetypes directory first
                snprintf(icon_path, sizeof(icon_path), 
                        "%s/%dx%d/mimetypes/%s.%s", 
                        theme_dirs[t], sizes[s], sizes[s], icon_name, extensions[e]);
                
                struct stat st;
                if (stat(icon_path, &st) == 0) {
                    return strdup(icon_path);
                }
                
                // Try apps directory
                snprintf(icon_path, sizeof(icon_path), 
                        "%s/%dx%d/apps/%s.%s", 
                        theme_dirs[t], sizes[s], sizes[s], icon_name, extensions[e]);
                
                if (stat(icon_path, &st) == 0) {
                    return strdup(icon_path);
                }
                
                // Try scalable directories
                snprintf(icon_path, sizeof(icon_path), 
                        "%s/scalable/mimetypes/%s.%s", 
                        theme_dirs[t], icon_name, extensions[e]);
                
                if (stat(icon_path, &st) == 0) {
                    return strdup(icon_path);
                }
                
                snprintf(icon_path, sizeof(icon_path), 
                        "%s/scalable/apps/%s.%s", 
                        theme_dirs[t], icon_name, extensions[e]);
                
                if (stat(icon_path, &st) == 0) {
                    return strdup(icon_path);
                }
            }
        }
        
        // Try direct in theme root (like /usr/share/pixmaps)
        for (int e = 0; extensions[e]; e++) {
            snprintf(icon_path, sizeof(icon_path), 
                    "%s/%s.%s", theme_dirs[t], icon_name, extensions[e]);
            
            struct stat st;
            if (stat(icon_path, &st) == 0) {
                return strdup(icon_path);
            }
        }
    }
    
    return NULL; // No icon found
}

static gboolean load_system_icon_to_png(const char *icon_path, const char *output_path, int size) {
    // Check if it's already a PNG file
    if (g_str_has_suffix(icon_path, ".png")) {
        // Load PNG and scale if needed
        GError *error = NULL;
        GdkPixbuf *pixbuf = gdk_pixbuf_new_from_file(icon_path, &error);
        if (!pixbuf) {
            if (error) g_error_free(error);
            return FALSE;
        }
        
        // Scale if necessary
        GdkPixbuf *scaled_pixbuf = NULL;
        int original_width = gdk_pixbuf_get_width(pixbuf);
        int original_height = gdk_pixbuf_get_height(pixbuf);
        
        if (original_width != size || original_height != size) {
            scaled_pixbuf = gdk_pixbuf_scale_simple(pixbuf, size, size, GDK_INTERP_BILINEAR);
            g_object_unref(pixbuf);
            pixbuf = scaled_pixbuf;
        }
        
        // Save as PNG
        gboolean success = gdk_pixbuf_save(pixbuf, output_path, "png", &error, NULL);
        g_object_unref(pixbuf);
        if (error) g_error_free(error);
        
        return success;
    }
    
    // Handle SVG files using our existing function
    if (g_str_has_suffix(icon_path, ".svg")) {
        return convert_svg_to_png(icon_path, output_path, size);
    }
    
    // Handle XPM and other formats via GdkPixbuf
    GError *error = NULL;
    GdkPixbuf *pixbuf = gdk_pixbuf_new_from_file_at_scale(icon_path, size, size, TRUE, &error);
    if (!pixbuf) {
        if (error) g_error_free(error);
        return FALSE;
    }
    
    gboolean success = gdk_pixbuf_save(pixbuf, output_path, "png", &error, NULL);
    g_object_unref(pixbuf);
    if (error) g_error_free(error);
    
    return success;
}

static gboolean create_system_icon_fallback(const char *elf_path, const char *output_path, int size) {
    const char *type = get_elf_type(elf_path);
    const char *de = get_current_desktop_environment();
    char *icon_path = NULL;
    
    // Define icon name arrays for different types and desktop environments
    const char* lib_icons[] = {
        "application-x-sharedlib",      // Standard
        "application-x-library",        // Alternative
        "mimetypes-application-x-sharedlib", // KDE style
        "package-x-generic",            // Generic package
        "application-x-executable",     // Fallback
        "exec",                         // Simple name
        "binary",                       // KDE/others
        NULL
    };
    
    const char* exe_icons[] = {
        "application-x-executable",     // Standard
        "application-x-ms-dos-executable", // Windows style
        "mimetypes-application-x-executable", // KDE style
        "exec",                         // Simple name
        "binary",                       // Alternative
        "application-x-ms-dos-exe",     // Another Windows style
        "system-run",                   // System action
        "utilities-terminal",           // Terminal/console
        "konsole",                      // KDE terminal
        "gnome-terminal",               // GNOME terminal
        "xfce-terminal",                // XFCE terminal
        "run",                          // Simple run icon
        NULL
    };
    
    // Try icons based on ELF type
    const char** icon_list = (strcmp(type, "lib") == 0) ? lib_icons : exe_icons;
    
    for (int i = 0; icon_list[i]; i++) {
        icon_path = find_system_icon(icon_list[i], size);
        if (icon_path) {
            if (getenv("ELFICON_DEBUG")) {
                fprintf(stderr, "Found system icon: %s\n", icon_path);
            }
            gboolean success = load_system_icon_to_png(icon_path, output_path, size);
            if (success) {
                if (getenv("ELFICON_DEBUG")) {
                    fprintf(stderr, "Successfully loaded system icon: %s\n", icon_path);
                }
                free(icon_path);
                return TRUE;
            } else {
                if (getenv("ELFICON_DEBUG")) {
                    fprintf(stderr, "Failed to load system icon: %s, trying next...\n", icon_path);
                }
            }
            free(icon_path);
            // Continue trying other icons if loading failed
        }
    }
    
    // Desktop-specific fallback icons
    if (strcmp(de, "KDE") == 0) {
        const char* kde_fallbacks[] = {
            "application-x-plasma", "kde", "kmenu", "start-here-kde", NULL
        };
        for (int i = 0; kde_fallbacks[i]; i++) {
            icon_path = find_system_icon(kde_fallbacks[i], size);
            if (icon_path) {
                gboolean success = load_system_icon_to_png(icon_path, output_path, size);
                free(icon_path);
                if (success) {
                    return TRUE;
                }
                // Continue trying other icons if loading failed
            }
        }
    } else if (strcmp(de, "GNOME") == 0 || strcmp(de, "Unity") == 0) {
        const char* gnome_fallbacks[] = {
            "gnome-foot", "start-here", "distributor-logo", NULL
        };
        for (int i = 0; gnome_fallbacks[i]; i++) {
            icon_path = find_system_icon(gnome_fallbacks[i], size);
            if (icon_path) {
                gboolean success = load_system_icon_to_png(icon_path, output_path, size);
                free(icon_path);
                if (success) {
                    return TRUE;
                }
                // Continue trying other icons if loading failed
            }
        }
    }
    
    return FALSE; // No system icon found
}

static const char* get_elf_arch(const char *elf_path) {
    static char result[16] = "unknown";
    char command[MAX_PATH + 32];
    FILE *fp;
    char buffer[256];
    
    snprintf(command, sizeof(command), "file \"%s\" 2>/dev/null", elf_path);
    fp = popen(command, "r");
    if (!fp) return result;
    
    if (fgets(buffer, sizeof(buffer), fp)) {
        if (strstr(buffer, "x86-64")) {
            strcpy(result, "x64");
        } else if (strstr(buffer, "80386") || strstr(buffer, "i386")) {
            strcpy(result, "x86");
        } else if (strstr(buffer, "ARM") || strstr(buffer, "aarch64")) {
            strcpy(result, "ARM");
        } else if (strstr(buffer, "RISC-V")) {
            strcpy(result, "RISC-V");
        }
    }
    
    pclose(fp);
    return result;
} 