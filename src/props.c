/* props.c - diálogo de propiedades: General y Permisos
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * El tamaño de las carpetas se cuenta en segundo plano
 * (g_file_measure_disk_usage_async), así que el diálogo abre enseguida
 * aunque la carpeta tenga miles de archivos.
 */
#include <string.h>
#include <unistd.h>
#include "crowfiler.h"

#define INFO_ATTRS "standard::*,time::modified,time::access,unix::mode,unix::uid,unix::gid," \
                   "owner::user,owner::group,access::can-write,access::can-execute"

typedef struct {
    GtkWidget    *dlg, *size_label;
    GCancellable *cancel;
    GList        *files;
    int           pending;           /* mediciones en curso */
    gboolean      exclude_self;      /* una carpeta sola: contar lo de adentro */
    guint64       bytes, nfiles, ndirs;
    /* permisos */
    GFile        *file;
    guint32       mode;
    GtkWidget    *checks[3][3], *octal;
    gboolean      syncing;
} Props;

static void
props_free(Props *p)
{
    g_cancellable_cancel(p->cancel);
    g_object_unref(p->cancel);
    g_list_free_full(p->files, g_object_unref);
    g_free(p);
}

static GtkWidget *
add_row(GtkWidget *table, int row, const char *title, const char *value)
{
    GtkWidget *t = gtk_label_new(NULL);
    GtkWidget *v = gtk_label_new(value);
    char      *m = g_markup_printf_escaped("<b>%s</b>", title);

    gtk_label_set_markup(GTK_LABEL(t), m);
    g_free(m);
    gtk_misc_set_alignment(GTK_MISC(t), 1, 0);
    gtk_misc_set_alignment(GTK_MISC(v), 0, 0);
    gtk_label_set_selectable(GTK_LABEL(v), TRUE);
    gtk_label_set_line_wrap(GTK_LABEL(v), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(v), PANGO_WRAP_WORD_CHAR);
    gtk_widget_set_size_request(v, 300, -1);
    gtk_table_attach(GTK_TABLE(table), t, 0, 1, row, row + 1, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(table), v, 1, 2, row, row + 1, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
    return v;
}

static char *
long_size(goffset size)
{
    char *s = format_size(size);
    char *n, *r;

    if (size < 1024)
        return s;
    /* tamaño exacto en bytes, con separador de miles del idioma */
    n = g_strdup_printf("%'" G_GINT64_FORMAT, (gint64)size);
    r = g_strdup_printf(_("%s (%s bytes)"), s, n);
    g_free(n);
    g_free(s);
    return r;
}

static char *
long_time(guint64 t)
{
    GDateTime *dt;
    char      *s;

    if (!t)
        return g_strdup("—");
    dt = g_date_time_new_from_unix_local((gint64)t);
    /* TRANSLATORS: fecha completa en el diálogo de propiedades */
    s = g_date_time_format(dt, _("%A %d %B %Y, %H:%M:%S"));
    g_date_time_unref(dt);
    return s;
}

/* ---- tamaño de carpetas en segundo plano ----------------------------- */

static void
show_measure(Props *p, gboolean done)
{
    char *sz = long_size((goffset)p->bytes);
    char *nf = g_strdup_printf("%'" G_GUINT64_FORMAT, p->nfiles);
    char *nd = g_strdup_printf("%'" G_GUINT64_FORMAT, p->ndirs);
    char *cnt = g_strdup_printf(ngettext("%s file", "%s files", (gulong)p->nfiles), nf);
    char *dirs = g_strdup_printf(ngettext("%s folder", "%s folders", (gulong)p->ndirs), nd);
    char *s = g_strdup_printf("%s — %s, %s%s", sz, cnt, dirs, done ? "" : " …");
    gtk_label_set_text(GTK_LABEL(p->size_label), s);
    g_free(s);
    g_free(dirs);
    g_free(cnt);
    g_free(nd);
    g_free(nf);
    g_free(sz);
}

static void
measure_ready(GObject *src, GAsyncResult *res, gpointer data)
{
    Props  *p = data;
    guint64 bytes = 0, dirs = 0, files = 0;
    GError *err = NULL;

    if (!g_file_measure_disk_usage_finish(G_FILE(src), res, &bytes, &dirs, &files, &err)) {
        gboolean cancelled = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED);
        g_error_free(err);
        if (cancelled)
            return;   /* el diálogo se cerró: p ya no existe */
    }
    p->bytes += bytes;
    p->ndirs += (p->exclude_self && dirs > 0) ? dirs - 1 : dirs;
    p->nfiles += files;
    p->pending--;
    show_measure(p, p->pending == 0);
}

/* ---- abrir con ------------------------------------------------------- */

static void
on_change_app(GtkButton *b, Props *p)
{
    const char *type = g_object_get_data(G_OBJECT(b), "type");
    GtkLabel   *lbl = g_object_get_data(G_OBJECT(b), "label");
    char       *what = g_file_get_basename(p->files->data);
    char       *disp = g_filename_display_name(what);
    gboolean    remember;
    GAppInfo   *app = choose_app(GTK_WINDOW(p->dlg), disp, type, &remember);

    if (app) {
        GError *err = NULL;
        /* acá elegir es justamente cambiar la predeterminada */
        if (g_app_info_set_as_default_for_type(app, type, &err))
            gtk_label_set_text(lbl, g_app_info_get_name(app));
        else {
            error_dialog(GTK_WINDOW(p->dlg), _("Could not save it as the default application"),
                         err->message);
            g_error_free(err);
        }
        g_object_unref(app);
    }
    g_free(disp);
    g_free(what);
}

/* ---- permisos -------------------------------------------------------- */

static const guint32 bits[3][3] = {
    { 0400, 0200, 0100 },   /* dueño: leer, escribir, ejecutar */
    { 0040, 0020, 0010 },   /* grupo */
    { 0004, 0002, 0001 },   /* otros */
};

static void
show_octal(Props *p)
{
    char s[8];
    g_snprintf(s, sizeof s, "%03o", p->mode & 0777);
    gtk_label_set_text(GTK_LABEL(p->octal), s);
}

static void
on_perm_toggled(GtkToggleButton *tb, Props *p)
{
    guint32 bit = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(tb), "bit"));
    guint32 mode = gtk_toggle_button_get_active(tb) ? p->mode | bit : p->mode & ~bit;
    GError *err = NULL;

    if (p->syncing)
        return;
    if (g_file_set_attribute_uint32(p->file, G_FILE_ATTRIBUTE_UNIX_MODE, mode,
                                    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, &err)) {
        p->mode = mode;
        show_octal(p);
    } else {
        error_dialog(GTK_WINDOW(p->dlg), _("Could not change the permissions"), err->message);
        g_error_free(err);
        p->syncing = TRUE;
        gtk_toggle_button_set_active(tb, (p->mode & bit) != 0);
        p->syncing = FALSE;
    }
}

static GtkWidget *
permissions_page(Props *p, GFileInfo *info, gboolean is_dir)
{
    static const char *who[3] = { N_("Owner"), N_("Group"), N_("Others") };
    GtkWidget  *table = gtk_table_new(6, 4, FALSE);
    const char *what[3] = { _("Read"), _("Write"), is_dir ? _("Enter") : _("Run") };
    gboolean    mine = g_file_info_get_attribute_uint32(info, G_FILE_ATTRIBUTE_UNIX_UID) == getuid();
    char       *s;
    int         i, j;

    gtk_container_set_border_width(GTK_CONTAINER(table), 12);
    gtk_table_set_row_spacings(GTK_TABLE(table), 6);
    gtk_table_set_col_spacings(GTK_TABLE(table), 12);

    s = g_strdup_printf("%s / %s",
        g_file_info_get_attribute_string(info, G_FILE_ATTRIBUTE_OWNER_USER) ?
            g_file_info_get_attribute_string(info, G_FILE_ATTRIBUTE_OWNER_USER) : "?",
        g_file_info_get_attribute_string(info, G_FILE_ATTRIBUTE_OWNER_GROUP) ?
            g_file_info_get_attribute_string(info, G_FILE_ATTRIBUTE_OWNER_GROUP) : "?");
    {
        GtkWidget *l = gtk_label_new(NULL);
        char      *m = g_markup_printf_escaped("<b>%s</b>  %s", _("Owner / group:"), s);
        gtk_label_set_markup(GTK_LABEL(l), m);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_table_attach(GTK_TABLE(table), l, 0, 4, 0, 1, GTK_FILL, GTK_FILL, 0, 4);
        g_free(m);
    }
    g_free(s);

    for (j = 0; j < 3; j++) {
        GtkWidget *h = gtk_label_new(what[j]);
        gtk_table_attach(GTK_TABLE(table), h, j + 1, j + 2, 1, 2, GTK_FILL, GTK_FILL, 0, 0);
    }
    for (i = 0; i < 3; i++) {
        GtkWidget *l = gtk_label_new(_(who[i]));
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_table_attach(GTK_TABLE(table), l, 0, 1, i + 2, i + 3, GTK_FILL, GTK_FILL, 0, 0);
        for (j = 0; j < 3; j++) {
            GtkWidget *c = gtk_check_button_new();
            GtkWidget *al = gtk_alignment_new(0.5, 0.5, 0, 0);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c), (p->mode & bits[i][j]) != 0);
            gtk_widget_set_sensitive(c, mine || getuid() == 0);
            g_object_set_data(G_OBJECT(c), "bit", GUINT_TO_POINTER(bits[i][j]));
            g_signal_connect(c, "toggled", G_CALLBACK(on_perm_toggled), p);
            gtk_container_add(GTK_CONTAINER(al), c);
            gtk_table_attach(GTK_TABLE(table), al, j + 1, j + 2, i + 2, i + 3, GTK_FILL, GTK_FILL, 0, 0);
            p->checks[i][j] = c;
        }
    }
    {
        GtkWidget *l = gtk_label_new(_("In numbers:"));
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        p->octal = gtk_label_new("");
        gtk_label_set_selectable(GTK_LABEL(p->octal), TRUE);
        gtk_misc_set_alignment(GTK_MISC(p->octal), 0, 0.5);
        gtk_table_attach(GTK_TABLE(table), l, 0, 1, 5, 6, GTK_FILL, GTK_FILL, 0, 8);
        gtk_table_attach(GTK_TABLE(table), p->octal, 1, 4, 5, 6, GTK_FILL, GTK_FILL, 0, 8);
        show_octal(p);
    }
    if (!mine && getuid() != 0) {
        GtkWidget *l = gtk_label_new(_("Only the owner can change the permissions."));
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_table_attach(GTK_TABLE(table), l, 0, 4, 6, 7, GTK_FILL, GTK_FILL, 0, 0);
    }
    return table;
}

/* ---- el diálogo ----------------------------------------------------- */

void
props_show(GtkWindow *parent, GList *files)
{
    Props     *p;
    GtkWidget *nb, *top, *table, *img, *name, *area;
    GFileInfo *info = NULL;
    GError    *err = NULL;
    GList     *l;
    int        row = 0, n = g_list_length(files);
    char      *s, *title;

    if (!files)
        return;
    p = g_new0(Props, 1);
    p->cancel = g_cancellable_new();
    for (l = files; l; l = l->next)
        p->files = g_list_append(p->files, g_object_ref(l->data));

    if (n == 1) {
        info = g_file_query_info(files->data, INFO_ATTRS, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                 NULL, &err);
        if (!info) {
            error_dialog(parent, _("Could not read the properties"), err->message);
            g_error_free(err);
            props_free(p);
            return;
        }
        title = g_strdup_printf(_("%s — Properties"), g_file_info_get_display_name(info));
    } else {
        title = g_strdup_printf(ngettext("%d item — Properties", "%d items — Properties", n), n);
    }

    p->dlg = gtk_dialog_new_with_buttons(title, parent, GTK_DIALOG_DESTROY_WITH_PARENT,
                                         GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    g_free(title);
    g_signal_connect(p->dlg, "response", G_CALLBACK(gtk_widget_destroy), NULL);
    g_signal_connect_swapped(p->dlg, "destroy", G_CALLBACK(props_free), p);
    area = gtk_dialog_get_content_area(GTK_DIALOG(p->dlg));
    nb = gtk_notebook_new();
    gtk_container_set_border_width(GTK_CONTAINER(nb), 6);
    gtk_box_pack_start(GTK_BOX(area), nb, TRUE, TRUE, 0);

    /* ---- General ---- */
    top = gtk_vbox_new(FALSE, 12);
    gtk_container_set_border_width(GTK_CONTAINER(top), 12);
    {
        GtkWidget *hb = gtk_hbox_new(FALSE, 12);
        GIcon     *gi = NULL;
        GdkPixbuf *pix;
        gboolean   dir = info && g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY;

        if (info) {
            const char *ct = g_file_info_get_content_type(info);
            gi = dir ? g_themed_icon_new("folder") : ct ? g_content_type_get_icon(ct) : NULL;
        } else {
            gi = g_themed_icon_new("edit-copy");
        }
        pix = icon_for_gicon(gi, 48, dir);
        img = gtk_image_new_from_pixbuf(pix);
        g_object_unref(pix);
        if (gi)
            g_object_unref(gi);
        name = gtk_label_new(NULL);
        if (info)
            s = g_markup_printf_escaped("<big><b>%s</b></big>", g_file_info_get_display_name(info));
        else
            s = g_markup_printf_escaped("<big><b>%s</b></big>",
                                        gtk_window_get_title(GTK_WINDOW(p->dlg)));
        gtk_label_set_markup(GTK_LABEL(name), s);
        g_free(s);
        gtk_label_set_selectable(GTK_LABEL(name), TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_MIDDLE);
        gtk_misc_set_alignment(GTK_MISC(name), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(hb), img, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(hb), name, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(top), hb, FALSE, FALSE, 0);
    }
    table = gtk_table_new(8, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(table), 6);
    gtk_table_set_col_spacings(GTK_TABLE(table), 12);
    gtk_box_pack_start(GTK_BOX(top), table, FALSE, FALSE, 0);

    if (info) {
        GFileType   ft = g_file_info_get_file_type(info);
        const char *ct = g_file_info_get_content_type(info);
        GFile      *parent_dir = g_file_get_parent(files->data);
        char       *desc = ct ? g_content_type_get_description(ct) : g_strdup("");
        char       *mime = ct ? g_content_type_get_mime_type(ct) : NULL;

        s = mime ? g_strdup_printf("%s (%s)", desc, mime) : g_strdup(desc);
        add_row(table, row++, _("Type:"), s);
        g_free(s);
        if (parent_dir) {
            s = display_path(parent_dir);
            add_row(table, row++, _("Location:"), s);
            g_free(s);
            g_object_unref(parent_dir);
        }
        if (g_file_info_get_is_symlink(info))
            add_row(table, row++, _("Link to:"), g_file_info_get_symlink_target(info));

        if (ft == G_FILE_TYPE_DIRECTORY) {
            p->size_label = add_row(table, row++, _("Contents:"), _("Counting…"));
            p->exclude_self = TRUE;
        } else {
            s = long_size(g_file_info_get_size(info));
            add_row(table, row++, _("Size:"), s);
            g_free(s);
        }
        s = long_time(g_file_info_get_attribute_uint64(info, G_FILE_ATTRIBUTE_TIME_MODIFIED));
        add_row(table, row++, _("Modified:"), s);
        g_free(s);
        s = long_time(g_file_info_get_attribute_uint64(info, G_FILE_ATTRIBUTE_TIME_ACCESS));
        add_row(table, row++, _("Accessed:"), s);
        g_free(s);

        /* con qué se abre, y cambiarlo */
        if (ft == G_FILE_TYPE_REGULAR && ct) {
            GAppInfo  *def = g_app_info_get_default_for_type(ct, FALSE);
            GtkWidget *hb = gtk_hbox_new(FALSE, 6), *lbl, *btn, *t;
            char      *m = g_markup_printf_escaped("<b>%s</b>", _("Opens with:"));
            lbl = gtk_label_new(def ? g_app_info_get_name(def) : _("(nothing)"));
            gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
            btn = gtk_button_new_with_mnemonic(_("C_hange…"));
            g_object_set_data_full(G_OBJECT(btn), "type", g_strdup(ct), g_free);
            g_object_set_data(G_OBJECT(btn), "label", lbl);
            g_signal_connect(btn, "clicked", G_CALLBACK(on_change_app), p);
            gtk_box_pack_start(GTK_BOX(hb), lbl, TRUE, TRUE, 0);
            gtk_box_pack_start(GTK_BOX(hb), btn, FALSE, FALSE, 0);
            t = gtk_label_new(NULL);
            gtk_label_set_markup(GTK_LABEL(t), m);
            gtk_misc_set_alignment(GTK_MISC(t), 1, 0.5);
            g_free(m);
            gtk_table_attach(GTK_TABLE(table), t, 0, 1, row, row + 1, GTK_FILL, GTK_FILL, 0, 0);
            gtk_table_attach(GTK_TABLE(table), hb, 1, 2, row, row + 1, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
            row++;
            if (def)
                g_object_unref(def);
        }
        g_free(mime);
        g_free(desc);
    } else {
        p->size_label = add_row(table, row++, _("Total size:"), _("Counting…"));
    }

    gtk_notebook_append_page(GTK_NOTEBOOK(nb), top, gtk_label_new(_("General")));

    /* ---- Permisos (de un solo elemento, en un disco local) ---- */
    if (info && g_file_info_has_attribute(info, G_FILE_ATTRIBUTE_UNIX_MODE)) {
        p->file = files->data;
        p->mode = g_file_info_get_attribute_uint32(info, G_FILE_ATTRIBUTE_UNIX_MODE);
        gtk_notebook_append_page(GTK_NOTEBOOK(nb),
            permissions_page(p, info, g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY),
            gtk_label_new(_("Permissions")));
    }

    /* tamaños en segundo plano (carpetas o varios elementos) */
    if (p->size_label) {
        for (l = p->files; l; l = l->next) {
            p->pending++;
            g_file_measure_disk_usage_async(l->data, G_FILE_MEASURE_APPARENT_SIZE,
                                            G_PRIORITY_LOW, p->cancel, NULL, NULL,
                                            measure_ready, p);
        }
    }
    if (info)
        g_object_unref(info);
    gtk_widget_show_all(p->dlg);
}
