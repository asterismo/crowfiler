/* prefs.c - preferencias en ~/.config/crowfiler/crowfiler.conf
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include "crowfiler.h"

Prefs prefs;

#define GROUP "crowfiler"

static const char *sort_names[N_SORTS] = { "name", "size", "type", "mtime" };
static const char *view_names[N_VIEWS] = { "icons", "details", "compact" };

/* en el mismo orden que los formatos de archive.c */
static const char *density_names[] = { "tight", "normal", "loose" };
static const char *fmt_names[] = { "tar.gz", "tar.xz", "tar.bz2", "zip", "7z" };

static void
get_str(GKeyFile *kf, const char *key, char **dst)
{
    char *s = g_key_file_get_string(kf, GROUP, key, NULL);
    if (s) {
        g_free(*dst);
        *dst = g_strstrip(s);
    }
}

static char *
conf_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "crowfiler", "crowfiler.conf", NULL);
}

static int
get_int(GKeyFile *kf, const char *key, int def)
{
    GError *err = NULL;
    int     val = g_key_file_get_integer(kf, GROUP, key, &err);
    if (err) {
        g_error_free(err);
        return def;
    }
    return val;
}

static int
get_enum(GKeyFile *kf, const char *key, const char **names, int n, int def)
{
    char *s = g_key_file_get_string(kf, GROUP, key, NULL);
    int   i, res = def;

    if (s) {
        for (i = 0; i < n; i++)
            if (g_str_equal(s, names[i]))
                res = i;
        g_free(s);
    }
    return res;
}

void
prefs_load(void)
{
    GKeyFile *kf = g_key_file_new();
    char     *path = conf_path();
    int       i;

    prefs.view          = VIEW_ICONS;
    prefs.icon_size     = ICON_SIZE_DEFAULT;
    prefs.sort          = SORT_NAME;
    prefs.sort_desc     = FALSE;
    prefs.show_hidden   = FALSE;
    prefs.dirs_first    = TRUE;
    prefs.sidebar       = TRUE;
    prefs.sidebar_width = 190;   /* con los íconos de 24 px entra «Sistema de archivos» */
    prefs.win_w         = 820;
    prefs.win_h         = 560;
    prefs.maximized     = FALSE;
    prefs.thumbnails    = TRUE;
    prefs.single_click  = FALSE;
    prefs.terminal_follow = FALSE;
    prefs.thumb_max_mb  = 40;
    prefs.archive_format = 0;
    prefs.density       = 1;
    prefs.terminal      = FALSE;
    prefs.terminal_height = 180;
    g_free(prefs.terminal_font);
    prefs.terminal_font = g_strdup("Monospace 10");
    g_free(prefs.terminal_fg);
    prefs.terminal_fg   = g_strdup("#d3d7cf");   /* Tango, como GNOME 2 y XFCE */
    g_free(prefs.terminal_bg);
    prefs.terminal_bg   = g_strdup("#2e3436");
    g_free(prefs.terminal_cmd);
    prefs.terminal_cmd  = g_strdup("");
    prefs.col_width[SORT_NAME]  = 280;
    prefs.col_width[SORT_SIZE]  = 80;
    prefs.col_width[SORT_TYPE]  = 150;
    prefs.col_width[SORT_MTIME] = 130;

    if (g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL)) {
        prefs.view          = get_enum(kf, "view", view_names, N_VIEWS, VIEW_ICONS);
        prefs.icon_size     = CLAMP(get_int(kf, "icon_size", ICON_SIZE_DEFAULT),
                                    ICON_SIZE_MIN, ICON_SIZE_MAX);
        prefs.sort          = get_enum(kf, "sort", sort_names, N_SORTS, SORT_NAME);
        prefs.sort_desc     = get_int(kf, "sort_descending", 0) != 0;
        prefs.show_hidden   = get_int(kf, "show_hidden", 0) != 0;
        prefs.single_click  = get_int(kf, "single_click", 0) != 0;
        prefs.terminal_follow = get_int(kf, "terminal_follow", 0) != 0;
        prefs.dirs_first    = get_int(kf, "folders_first", 1) != 0;
        prefs.sidebar       = get_int(kf, "sidebar", 1) != 0;
        prefs.sidebar_width = CLAMP(get_int(kf, "sidebar_width", 190), 80, 600);
        prefs.win_w         = CLAMP(get_int(kf, "width", 820), 300, 8000);
        prefs.win_h         = CLAMP(get_int(kf, "height", 560), 200, 8000);
        prefs.maximized     = get_int(kf, "maximized", 0) != 0;
        prefs.thumbnails    = get_int(kf, "thumbnails", 1) != 0;
        prefs.thumb_max_mb  = CLAMP(get_int(kf, "thumbnail_max_mb", 40), 1, 4096);
        prefs.archive_format = get_enum(kf, "archive_format", fmt_names, G_N_ELEMENTS(fmt_names), 0);
        prefs.density       = get_enum(kf, "density", density_names, 3, 1);
        prefs.terminal      = get_int(kf, "terminal", 0) != 0;
        prefs.terminal_height = CLAMP(get_int(kf, "terminal_height", 180), 60, 2000);
        get_str(kf, "terminal_font", &prefs.terminal_font);
        get_str(kf, "terminal_fg", &prefs.terminal_fg);
        get_str(kf, "terminal_bg", &prefs.terminal_bg);
        get_str(kf, "terminal_command", &prefs.terminal_cmd);
        for (i = 0; i < N_SORTS; i++) {
            char *k = g_strdup_printf("column_%s", sort_names[i]);
            prefs.col_width[i] = CLAMP(get_int(kf, k, prefs.col_width[i]), 30, 2000);
            g_free(k);
        }
    }
    g_key_file_free(kf);
    g_free(path);
}

void
prefs_save(void)
{
    GKeyFile *kf = g_key_file_new();
    char     *path = conf_path();
    char     *dir = g_path_get_dirname(path);
    char     *data;
    gsize     len;
    int       i;

    g_key_file_set_string(kf, GROUP, "view", view_names[prefs.view]);
    g_key_file_set_integer(kf, GROUP, "icon_size", prefs.icon_size);
    g_key_file_set_string(kf, GROUP, "sort", sort_names[prefs.sort]);
    g_key_file_set_integer(kf, GROUP, "sort_descending", prefs.sort_desc);
    g_key_file_set_integer(kf, GROUP, "show_hidden", prefs.show_hidden);
    g_key_file_set_integer(kf, GROUP, "single_click", prefs.single_click);
    g_key_file_set_integer(kf, GROUP, "terminal_follow", prefs.terminal_follow);
    g_key_file_set_integer(kf, GROUP, "folders_first", prefs.dirs_first);
    g_key_file_set_integer(kf, GROUP, "sidebar", prefs.sidebar);
    g_key_file_set_integer(kf, GROUP, "sidebar_width", prefs.sidebar_width);
    g_key_file_set_integer(kf, GROUP, "width", prefs.win_w);
    g_key_file_set_integer(kf, GROUP, "height", prefs.win_h);
    g_key_file_set_integer(kf, GROUP, "maximized", prefs.maximized);
    g_key_file_set_integer(kf, GROUP, "thumbnails", prefs.thumbnails);
    g_key_file_set_integer(kf, GROUP, "thumbnail_max_mb", prefs.thumb_max_mb);
    g_key_file_set_string(kf, GROUP, "archive_format",
                          fmt_names[CLAMP(prefs.archive_format, 0, (int)G_N_ELEMENTS(fmt_names) - 1)]);
    g_key_file_set_string(kf, GROUP, "density", density_names[CLAMP(prefs.density, 0, 2)]);
    g_key_file_set_integer(kf, GROUP, "terminal", prefs.terminal);
    g_key_file_set_integer(kf, GROUP, "terminal_height", prefs.terminal_height);
    g_key_file_set_string(kf, GROUP, "terminal_font", prefs.terminal_font);
    g_key_file_set_string(kf, GROUP, "terminal_fg", prefs.terminal_fg);
    g_key_file_set_string(kf, GROUP, "terminal_bg", prefs.terminal_bg);
    g_key_file_set_string(kf, GROUP, "terminal_command", prefs.terminal_cmd);
    for (i = 0; i < N_SORTS; i++) {
        char *k = g_strdup_printf("column_%s", sort_names[i]);
        g_key_file_set_integer(kf, GROUP, k, prefs.col_width[i]);
        g_free(k);
    }

    data = g_key_file_to_data(kf, &len, NULL);
    g_mkdir_with_parents(dir, 0700);
    g_file_set_contents(path, data, len, NULL);
    g_free(data);
    g_free(dir);
    g_free(path);
    g_key_file_free(kf);
}
