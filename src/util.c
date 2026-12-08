/* util.c - íconos, formatos, rutas y abrir archivos
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <time.h>
#include "crowfiler.h"

/* ---- íconos ---------------------------------------------------------- */

/* Caché "ícono@tamaño" -> GdkPixbuf: en una carpeta con 5000 fotos JPEG
 * el ícono es el mismo, así que se dibuja una sola vez. */
static GHashTable *icon_cache;

void
icon_cache_clear(void)
{
    if (icon_cache)
        g_hash_table_remove_all(icon_cache);
}

static GdkPixbuf *
fallback_icon(int size, gboolean is_dir)
{
    GtkIconTheme *theme = gtk_icon_theme_get_default();
    const char   *names[] = { is_dir ? "folder" : "text-x-generic",
                              is_dir ? "gtk-directory" : "gtk-file", NULL };
    int i;

    for (i = 0; names[i]; i++) {
        GdkPixbuf *p = gtk_icon_theme_load_icon(theme, names[i], size,
                                                GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
        if (p)
            return p;
    }
    /* sin tema de íconos: un cuadrado gris para que algo se vea */
    {
        GdkPixbuf *p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, size, size);
        gdk_pixbuf_fill(p, is_dir ? 0xFFC93CFF : 0xC9D3E0FF);
        return p;
    }
}

GdkPixbuf *
icon_for_gicon(GIcon *gicon, int size, gboolean is_dir)
{
    char        *key, *str;
    GdkPixbuf   *pix = NULL;
    GtkIconInfo *info;

    if (!icon_cache)
        icon_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);

    str = gicon ? g_icon_to_string(gicon) : NULL;
    key = g_strdup_printf("%s@%d", str ? str : (is_dir ? "<dir>" : "<file>"), size);
    g_free(str);

    pix = g_hash_table_lookup(icon_cache, key);
    if (pix) {
        g_free(key);
        return g_object_ref(pix);
    }

    if (gicon) {
        info = gtk_icon_theme_lookup_by_gicon(gtk_icon_theme_get_default(), gicon, size,
                                              GTK_ICON_LOOKUP_FORCE_SIZE |
                                              GTK_ICON_LOOKUP_GENERIC_FALLBACK);
        if (info) {
            pix = gtk_icon_info_load_icon(info, NULL);
            gtk_icon_info_free(info);
        }
    }
    if (!pix)
        pix = fallback_icon(size, is_dir);
    /* algunos temas no respetan FORCE_SIZE con íconos fijos */
    if (gdk_pixbuf_get_width(pix) > size || gdk_pixbuf_get_height(pix) > size) {
        int        w = gdk_pixbuf_get_width(pix), h = gdk_pixbuf_get_height(pix);
        double     k = (double)size / MAX(w, h);
        GdkPixbuf *s = gdk_pixbuf_scale_simple(pix, MAX(1, (int)(w * k)),
                                               MAX(1, (int)(h * k)), GDK_INTERP_BILINEAR);
        g_object_unref(pix);
        pix = s;
    }
    g_hash_table_insert(icon_cache, key, g_object_ref(pix));
    return pix;
}

/* ---- formatos -------------------------------------------------------- */

char *
format_size(goffset size)
{
    /* con unidades de 1024 (KiB) pero escritas como las conoce todo el mundo */
    if (size < 1024)
        return g_strdup_printf(ngettext("%d byte", "%d bytes", (int)size), (int)size);
    if (size < 1024 * 1024)
        return g_strdup_printf(_("%.1f KB"), size / 1024.0);
    if (size < (goffset)1024 * 1024 * 1024)
        return g_strdup_printf(_("%.1f MB"), size / (1024.0 * 1024.0));
    return g_strdup_printf(_("%.1f GB"), size / (1024.0 * 1024.0 * 1024.0));
}

char *
format_time(gint64 t)
{
    GDateTime *dt, *now;
    char      *s;

    if (t <= 0)
        return g_strdup("");
    dt = g_date_time_new_from_unix_local(t);
    if (!dt)
        return g_strdup("");
    now = g_date_time_new_now_local();
    if (g_date_time_get_year(dt) == g_date_time_get_year(now) &&
        g_date_time_get_day_of_year(dt) == g_date_time_get_day_of_year(now))
        /* TRANSLATORS: archivo modificado hoy */
        s = g_date_time_format(dt, _("Today %H:%M"));
    else
        /* TRANSLATORS: formato de fecha de g_date_time_format */
        s = g_date_time_format(dt, _("%Y-%m-%d %H:%M"));
    g_date_time_unref(dt);
    g_date_time_unref(now);
    return s;
}

/* ---- rutas ----------------------------------------------------------- */

char *
display_path(GFile *f)
{
    char *path = g_file_get_path(f);
    char *res;

    if (!path)
        return g_file_get_parse_name(f);   /* trash:///, sftp://… */
    res = g_filename_display_name(path);
    g_free(path);
    return res;
}

/* Lo que se escribe en la barra de ubicación: ruta absoluta, ~/…, una URI
 * (trash:///, sftp://…) o una ruta relativa a la carpeta actual. */
GFile *
parse_location(const char *text, GFile *cwd)
{
    char  *t = g_strstrip(g_strdup(text));
    GFile *f;

    if (!*t) {
        g_free(t);
        return NULL;
    }
    if (t[0] == '~' && (t[1] == '\0' || t[1] == '/')) {
        char *p = g_build_filename(g_get_home_dir(), t + 1, NULL);
        f = g_file_new_for_path(p);
        g_free(p);
    } else if (t[0] == '/' || strstr(t, "://") || g_str_has_prefix(t, "trash:")) {
        f = g_file_parse_name(t);
    } else if (cwd) {
        f = g_file_resolve_relative_path(cwd, t);
    } else {
        f = g_file_new_for_commandline_arg(t);
    }
    g_free(t);
    return f;
}

/* ---- diálogos -------------------------------------------------------- */

void
error_dialog(GtkWindow *parent, const char *primary, const char *secondary)
{
    GtkWidget *d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                          GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", primary);
    if (secondary)
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", secondary);
    gtk_window_set_title(GTK_WINDOW(d), CROW_NAME);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

/* ---- abrir archivos -------------------------------------------------- */

static gboolean
is_program(GFile *file, GFileInfo *info)
{
    const char *type;

    if (!info || !g_file_info_get_attribute_boolean(info, G_FILE_ATTRIBUTE_ACCESS_CAN_EXECUTE))
        return FALSE;
    type = g_file_info_get_content_type(info);
    if (!type)
        return FALSE;
    /* un script de texto con permiso de ejecución se abre en el editor;
     * solo se pregunta por binarios y scripts que el sistema marca así */
    return g_content_type_is_a(type, "application/x-executable") ||
           g_content_type_is_a(type, "application/x-sharedlib") ||
           g_content_type_is_a(type, "application/x-pie-executable") ||
           g_content_type_is_a(type, "application/x-shellscript") ||
           g_content_type_is_a(type, "application/x-desktop");
}

static gboolean
run_program(GtkWindow *parent, GFile *file)
{
    char   *path = g_file_get_path(file);
    char   *dir, *argv[2];
    GError *err = NULL;
    gboolean ok;

    if (!path)
        return FALSE;
    dir = g_path_get_dirname(path);
    argv[0] = path;
    argv[1] = NULL;
    ok = g_spawn_async(dir, argv, NULL, 0, NULL, NULL, NULL, &err);
    if (!ok) {
        error_dialog(parent, _("Could not run the program"), err->message);
        g_error_free(err);
    }
    g_free(dir);
    g_free(path);
    return ok;
}

/* Abre el archivo con la aplicación asociada del sistema (la misma que
 * usan Thunar, PCManFM o el escritorio: ~/.config/mimeapps.list). Si no
 * hay ninguna, prueba con xdg-open. Antes de ejecutar un programa,
 * pregunta. El diálogo «Abrir con» completo llega en la etapa 3. */
void
open_file(GtkWindow *parent, GFile *file, GFileInfo *info)
{
    GAppInfo   *app = NULL;
    const char *type = info ? g_file_info_get_content_type(info) : NULL;
    GError     *err = NULL;
    GList       l = { 0 };
    char       *name;

    name = g_file_get_basename(file);

    if (is_program(file, info)) {
        GtkWidget *d;
        int        r;
        char      *disp = g_filename_display_name(name);

        d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                   GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                   _("“%s” is a program. Run it?"), disp);
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s",
            _("Only run programs you trust."));
        gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                               _("_Open"), 1, _("_Run"), 2, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
        gtk_window_set_title(GTK_WINDOW(d), CROW_NAME);
        r = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        g_free(disp);
        if (r == 2) {
            run_program(parent, file);
            g_free(name);
            return;
        }
        if (r != 1) {
            g_free(name);
            return;
        }
        /* "Abrir": sigue abajo, con la aplicación asociada (un editor) */
    }

    if (type)
        app = g_app_info_get_default_for_type(type, !g_file_is_native(file));
    if (app) {
        GdkAppLaunchContext *ctx = gdk_app_launch_context_new();
        gdk_app_launch_context_set_screen(ctx, gtk_widget_get_screen(GTK_WIDGET(parent)));
        gdk_app_launch_context_set_timestamp(ctx, gtk_get_current_event_time());
        l.data = file;
        if (!g_app_info_launch(app, &l, G_APP_LAUNCH_CONTEXT(ctx), &err)) {
            char *disp = g_filename_display_name(name);
            char *msg = g_strdup_printf(_("Could not open “%s”"), disp);
            error_dialog(parent, msg, err->message);
            g_clear_error(&err);
            g_free(msg);
            g_free(disp);
        }
        g_object_unref(ctx);
        g_object_unref(app);
    } else {
        /* respaldo: xdg-open (xdg-utils) decide según el escritorio */
        char *uri = g_file_get_uri(file);
        char *argv[] = { "xdg-open", uri, NULL };
        if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &err)) {
            char *disp = g_filename_display_name(name);
            char *msg = g_strdup_printf(_("No application is set to open “%s”"), disp);
            error_dialog(parent, msg, _("“Open with” will come in a later version."));
            g_clear_error(&err);
            g_free(msg);
            g_free(disp);
        }
        g_free(uri);
    }
    g_free(name);
}
