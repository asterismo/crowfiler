/* tab.c - una pestaña: una carpeta, su listado y sus tres vistas
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * El listado es asíncrono y por lotes (g_file_enumerate_children_async
 * + next_files_async), así una carpeta con miles de archivos no traba la
 * ventana: los archivos van apareciendo. Después, un GFileMonitor avisa
 * de los cambios y se actualiza solo lo que cambió.
 *
 * Para no leer el contenido de cada archivo se usa el tipo "rápido"
 * (por la extensión): el tipo real se averigua recién al abrirlo.
 */
#include <string.h>
#include "crowfiler.h"

#define BATCH 200

#define LIST_ATTRS "standard::name,standard::display-name,standard::type," \
                   "standard::is-hidden,standard::is-backup,standard::size," \
                   "standard::fast-content-type,standard::is-symlink," \
                   "standard::target-uri,time::modified"

/* ---- datos de cada fila -------------------------------------------- */

static GHashTable *type_desc_cache;   /* tipo MIME -> descripción */

static const char *
type_description(const char *type)
{
    char *d;

    if (!type)
        return "";
    if (!type_desc_cache)
        type_desc_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    d = g_hash_table_lookup(type_desc_cache, type);
    if (!d) {
        d = g_content_type_get_description(type);
        g_hash_table_insert(type_desc_cache, g_strdup(type), d);
    }
    return d;
}

static int
current_icon_size(CrowTab *t)
{
    switch (t->mode) {
    case VIEW_DETAILS: return LIST_ICON_SIZE;
    case VIEW_COMPACT: return COMPACT_ICON_SIZE;
    default:           return prefs.icon_size;
    }
}

static GIcon *
icon_for_info(GFileInfo *info, gboolean is_dir)
{
    const char *type = g_file_info_get_attribute_string(info,
                           G_FILE_ATTRIBUTE_STANDARD_FAST_CONTENT_TYPE);
    if (is_dir)
        return g_themed_icon_new_with_default_fallbacks("folder");
    if (type)
        return g_content_type_get_icon(type);
    return g_themed_icon_new("text-x-generic");
}

/* ---- miniaturas ---------------------------------------------------- */

static gboolean
use_thumbs(CrowTab *t)
{
    return t->mode == VIEW_ICONS && prefs.thumbnails;
}

/* La miniatura ya dibujada al tamaño actual, si está en memoria. */
static GdkPixbuf *
cached_thumb(CrowTab *t, const char *name, gint64 mtime)
{
    GFile     *f = g_file_get_child(t->dir, name);
    char      *uri = g_file_get_uri(f);
    gboolean   large = prefs.icon_size > 128;
    GdkPixbuf *p = thumbs_lookup(uri, mtime, large), *res = NULL;

    if (!p && !large)   /* la grande también sirve, achicada */
        p = thumbs_lookup(uri, mtime, TRUE);
    if (p) {
        res = thumbs_decorate(p, prefs.icon_size);
        g_object_unref(p);
    }
    g_free(uri);
    g_object_unref(f);
    return res;
}

static void
set_row(CrowTab *t, GtkTreeIter *it, GFileInfo *info)
{
    const char *name = g_file_info_get_name(info);
    const char *disp = g_file_info_get_display_name(info);
    const char *type = g_file_info_get_attribute_string(info,
                           G_FILE_ATTRIBUTE_STANDARD_FAST_CONTENT_TYPE);
    GFileType   ft = g_file_info_get_file_type(info);
    gboolean    is_dir = ft == G_FILE_TYPE_DIRECTORY || ft == G_FILE_TYPE_MOUNTABLE;
    gboolean    hidden = g_file_info_get_is_hidden(info) || g_file_info_get_is_backup(info);
    goffset     size = g_file_info_get_size(info);
    gint64      mtime = (gint64)g_file_info_get_attribute_uint64(info, G_FILE_ATTRIBUTE_TIME_MODIFIED);
    GIcon      *gicon = icon_for_info(info, is_dir);
    GdkPixbuf  *pix = NULL;
    int         tstate = THUMB_NONE;
    char       *size_str = is_dir ? g_strdup("") : format_size(size);
    char       *time_str = format_time(mtime);
    char       *lower, *folded;

    if (!disp)
        disp = name;
    if (!is_dir && use_thumbs(t) && thumbs_can(type, size)) {
        pix = cached_thumb(t, name, mtime);
        if (pix)
            tstate = THUMB_OK;
    }
    if (!pix)
        pix = icon_for_gicon(gicon, current_icon_size(t), is_dir);
    /* orden natural ("foto2" antes que "foto10") y sin distinguir
     * mayúsculas: "a" y "B" van juntos */
    lower = g_utf8_casefold(disp, -1);
    folded = g_utf8_collate_key_for_filename(lower, -1);
    g_free(lower);

    gtk_list_store_set(t->store, it,
                       COL_ICON, pix,
                       COL_NAME, disp,
                       COL_FILENAME, name,
                       COL_COLLATE, folded,
                       COL_IS_DIR, is_dir,
                       COL_HIDDEN, hidden,
                       COL_SIZE, (gint64)(is_dir ? 0 : size),
                       COL_SIZE_STR, size_str,
                       COL_TYPE, is_dir ? "inode/directory" : (type ? type : ""),
                       COL_TYPE_STR, is_dir ? _("Folder") : type_description(type),
                       COL_MTIME, mtime,
                       COL_MTIME_STR, time_str,
                       COL_GICON, gicon,
                       COL_THUMB, tstate,
                       -1);
    g_object_unref(pix);
    g_object_unref(gicon);
    g_free(folded);
    g_free(size_str);
    g_free(time_str);
}

static void
count_row(CrowTab *t, GtkTreeIter *it, int sign)
{
    gboolean hidden, is_dir;
    gint64   size;

    gtk_tree_model_get(GTK_TREE_MODEL(t->store), it, COL_HIDDEN, &hidden,
                       COL_IS_DIR, &is_dir, COL_SIZE, &size, -1);
    t->n_items += sign;
    if (hidden)
        t->n_hidden += sign;
    else if (!is_dir)
        t->total_size += sign * size;
}

static void select_name(CrowTab *t, const char *name);

static void
upsert(CrowTab *t, GFileInfo *info)
{
    const char  *name = g_file_info_get_name(info);
    GtkTreeIter *it = g_hash_table_lookup(t->rows, name);

    if (it) {
        count_row(t, it, -1);
        set_row(t, it, info);
    } else {
        GtkTreeIter iter;
        gtk_list_store_insert(t->store, &iter, 0);
        set_row(t, &iter, info);
        it = g_slice_dup(GtkTreeIter, &iter);
        g_hash_table_insert(t->rows, g_strdup(name), it);
    }
    count_row(t, it, +1);
    if (t->pending_select && g_str_equal(t->pending_select, name)) {
        g_free(t->pending_select);
        t->pending_select = NULL;
        select_name(t, name);
    }
}

static void
remove_name(CrowTab *t, const char *name)
{
    GtkTreeIter *it = g_hash_table_lookup(t->rows, name);
    if (!it)
        return;
    count_row(t, it, -1);
    gtk_list_store_remove(t->store, it);
    g_hash_table_remove(t->rows, name);
}

static void
free_iter(gpointer p)
{
    g_slice_free(GtkTreeIter, p);
}

/* ---- orden ---------------------------------------------------------- */

static int
cmp_rows(GtkTreeModel *m, GtkTreeIter *a, GtkTreeIter *b, gpointer data)
{
    SortKey  key = GPOINTER_TO_INT(data);
    gboolean da, db;
    char    *ca, *cb;
    int      r = 0;

    gtk_tree_model_get(m, a, COL_IS_DIR, &da, -1);
    gtk_tree_model_get(m, b, COL_IS_DIR, &db, -1);
    /* las carpetas primero, también en orden descendente */
    if (prefs.dirs_first && da != db)
        return da ? -1 : 1;

    if (key == SORT_SIZE || key == SORT_MTIME) {
        gint64 va, vb;
        int    col = key == SORT_SIZE ? COL_SIZE : COL_MTIME;
        gtk_tree_model_get(m, a, col, &va, -1);
        gtk_tree_model_get(m, b, col, &vb, -1);
        r = va < vb ? -1 : va > vb;
    } else if (key == SORT_TYPE) {
        char *ta, *tb;
        gtk_tree_model_get(m, a, COL_TYPE_STR, &ta, -1);
        gtk_tree_model_get(m, b, COL_TYPE_STR, &tb, -1);
        r = g_utf8_collate(ta ? ta : "", tb ? tb : "");
        g_free(ta);
        g_free(tb);
    }
    if (r == 0) {   /* a igual tamaño, fecha o tipo: por nombre */
        gtk_tree_model_get(m, a, COL_COLLATE, &ca, -1);
        gtk_tree_model_get(m, b, COL_COLLATE, &cb, -1);
        r = strcmp(ca ? ca : "", cb ? cb : "");
        g_free(ca);
        g_free(cb);
        if (key != SORT_NAME)
            return r;          /* el desempate por nombre siempre A→Z */
    }
    return prefs.sort_desc ? -r : r;
}

void
tab_apply_sort(CrowTab *t)
{
    int i;

    /* se fuerza un reordenamiento aunque la columna sea la misma */
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(t->store),
                                         GTK_TREE_SORTABLE_UNSORTED_SORT_COLUMN_ID,
                                         GTK_SORT_ASCENDING);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(t->store), prefs.sort,
                                         GTK_SORT_ASCENDING);
    if (t->treeview)
        for (i = 0; i < N_SORTS; i++) {
            gtk_tree_view_column_set_sort_indicator(t->cols[i], i == (int)prefs.sort);
            gtk_tree_view_column_set_sort_order(t->cols[i],
                prefs.sort_desc ? GTK_SORT_DESCENDING : GTK_SORT_ASCENDING);
        }
}

/* ---- archivos ocultos ----------------------------------------------- */

/* "Árbol" y "arbol" se encuentran igual: minúsculas y sin tildes */
static char *
filter_fold(const char *s)
{
    char    *n = g_utf8_normalize(s, -1, G_NORMALIZE_NFD);
    char    *low = g_utf8_casefold(n ? n : s, -1);
    GString *out = g_string_new(NULL);
    const char *p;

    for (p = low; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_type(c) != G_UNICODE_NON_SPACING_MARK)
            g_string_append_unichar(out, c);
    }
    g_free(low);
    g_free(n);
    return g_string_free(out, FALSE);
}

static gboolean
row_visible(GtkTreeModel *m, GtkTreeIter *it, gpointer data)
{
    CrowTab *t = data;
    gboolean hidden, ok;
    char    *name, *f;

    if (!prefs.show_hidden) {
        gtk_tree_model_get(m, it, COL_HIDDEN, &hidden, -1);
        if (hidden)
            return FALSE;
    }
    if (!t->filter_key)
        return TRUE;
    gtk_tree_model_get(m, it, COL_NAME, &name, -1);
    f = name ? filter_fold(name) : NULL;
    ok = f && strstr(f, t->filter_key) != NULL;
    g_free(f);
    g_free(name);
    return ok;
}

/* Filtrar la carpeta mientras se escribe (Ctrl+F). NULL o "" lo quita. */
void
tab_set_filter(CrowTab *t, const char *text)
{
    g_free(t->filter_raw);
    g_free(t->filter_key);
    t->filter_raw = text && *text ? g_strdup(text) : NULL;
    t->filter_key = t->filter_raw ? filter_fold(text) : NULL;
    gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(t->filter));
    crow_window_update_status(t->win);
}

int
tab_visible_count(CrowTab *t)
{
    return gtk_tree_model_iter_n_children(t->filter, NULL);
}

void
tab_apply_hidden(CrowTab *t)
{
    gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(t->filter));
    crow_window_update_status(t->win);
}

/* ---- tamaño de íconos ----------------------------------------------- */

static gboolean
redraw_icon(GtkTreeModel *m, GtkTreePath *p, GtkTreeIter *it, gpointer data)
{
    CrowTab   *t = data;
    GIcon     *gicon;
    gboolean   is_dir;
    GdkPixbuf *pix;

    char      *name, *type;
    gint64     size, mtime;
    int        tstate = THUMB_NONE;

    gtk_tree_model_get(m, it, COL_GICON, &gicon, COL_IS_DIR, &is_dir, COL_FILENAME, &name,
                       COL_TYPE, &type, COL_SIZE, &size, COL_MTIME, &mtime, -1);
    pix = NULL;
    if (!is_dir && use_thumbs(t) && thumbs_can(type, size)) {
        pix = cached_thumb(t, name, mtime);
        if (pix)
            tstate = THUMB_OK;
    }
    if (!pix)
        pix = icon_for_gicon(gicon, current_icon_size(t), is_dir);
    gtk_list_store_set(t->store, it, COL_ICON, pix, COL_THUMB, tstate, -1);
    g_free(name);
    g_free(type);
    g_object_unref(pix);
    if (gicon)
        g_object_unref(gicon);
    return FALSE;
}

static void
setup_iconview_geometry(CrowTab *t)
{
    GtkIconView *iv = GTK_ICON_VIEW(t->iconview);
    GList       *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(iv));
    GtkCellRenderer *text = t->mode == VIEW_COMPACT ? g_list_nth_data(cells, 1) : NULL;
    int          w;

    if (t->mode == VIEW_COMPACT) {
        w = 200;
        gtk_icon_view_set_item_width(iv, w);
        gtk_icon_view_set_row_spacing(iv, 0);
        gtk_icon_view_set_column_spacing(iv, 4);
        gtk_icon_view_set_margin(iv, 4);
        gtk_icon_view_set_spacing(iv, 4);
        if (text)
            g_object_set(text, "wrap-width", -1, "ellipsize", PANGO_ELLIPSIZE_END,
                         "width", w - COMPACT_ICON_SIZE - 12, "xalign", 0.0, NULL);
    } else {
        /* las etiquetas crecen con el ícono, pero no tanto */
        w = MAX(96, prefs.icon_size + (prefs.icon_size >= 128 ? 16 : 40));
        gtk_icon_view_set_item_width(iv, w);
        gtk_icon_view_set_row_spacing(iv, 6);
        gtk_icon_view_set_column_spacing(iv, 6);
        gtk_icon_view_set_margin(iv, 8);
        gtk_icon_view_set_spacing(iv, 2);
    }
    g_list_free(cells);
}

void
tab_apply_icon_size(CrowTab *t)
{
    gtk_tree_model_foreach(GTK_TREE_MODEL(t->store), redraw_icon, t);
    if (t->iconview)
        setup_iconview_geometry(t);
    tab_request_thumbs(t);
}

void
tab_apply_thumbnails(CrowTab *t)
{
    if (t->cancel)
        thumbs_forget(t->cancel);
    tab_apply_icon_size(t);
}

static CrowTab *tab_from_cancel(GCancellable *c);

static void
on_thumb_done(ThumbJob *j)
{
    CrowTab     *t = tab_from_cancel(j->cancel);
    GtkTreeIter *it;
    gint64       mtime;
    int          state;

    if (!t || !(it = g_hash_table_lookup(t->rows, j->name)))
        return;
    gtk_tree_model_get(GTK_TREE_MODEL(t->store), it, COL_MTIME, &mtime, COL_THUMB, &state, -1);
    if (mtime != j->mtime || state != THUMB_PENDING)
        return;   /* el archivo cambió o la vista se rehízo: llegará otro pedido */
    if (j->result && use_thumbs(t)) {
        GdkPixbuf *p = thumbs_decorate(j->result, prefs.icon_size);
        gtk_list_store_set(t->store, it, COL_ICON, p, COL_THUMB, THUMB_OK, -1);
        g_object_unref(p);
    } else {
        gtk_list_store_set(t->store, it, COL_THUMB,
                           j->failed ? THUMB_FAILED : THUMB_NONE, -1);
    }
}

/* Pide las miniaturas de lo que se ve (y un poco más abajo). */
static gboolean
request_thumbs_idle(gpointer data)
{
    CrowTab     *t = data;
    GtkTreePath *start, *end;
    GtkTreeIter  fit;
    GArray      *rows;
    guint        i;
    int          extra = 12;   /* algunos de más, para cuando se baja */

    t->thumb_idle = 0;
    if (!use_thumbs(t) || !t->iconview || !t->cancel ||
        !gtk_icon_view_get_visible_range(GTK_ICON_VIEW(t->iconview), &start, &end))
        return FALSE;

    rows = g_array_new(FALSE, FALSE, sizeof(GtkTreeIter));
    if (gtk_tree_model_get_iter(t->filter, &fit, start)) {
        gboolean more = TRUE;
        while (more) {
            GtkTreePath *p = gtk_tree_model_get_path(t->filter, &fit);
            GtkTreeIter  cit;
            gboolean     past = gtk_tree_path_compare(p, end) > 0;
            gtk_tree_path_free(p);
            if (past && extra-- <= 0)
                break;
            gtk_tree_model_filter_convert_iter_to_child_iter(GTK_TREE_MODEL_FILTER(t->filter),
                                                             &cit, &fit);
            g_array_append_val(rows, cit);
            more = gtk_tree_model_iter_next(t->filter, &fit);
        }
    }
    gtk_tree_path_free(start);
    gtk_tree_path_free(end);

    for (i = 0; i < rows->len; i++) {
        GtkTreeIter *it = &g_array_index(rows, GtkTreeIter, i);
        char        *name, *type;
        gint64       size, mtime;
        gboolean     is_dir;
        int          state;

        gtk_tree_model_get(GTK_TREE_MODEL(t->store), it, COL_FILENAME, &name, COL_TYPE, &type,
                           COL_SIZE, &size, COL_MTIME, &mtime, COL_IS_DIR, &is_dir,
                           COL_THUMB, &state, -1);
        if (state == THUMB_NONE && !is_dir && thumbs_can(type, size)) {
            GdkPixbuf *p = cached_thumb(t, name, mtime);
            if (p) {
                gtk_list_store_set(t->store, it, COL_ICON, p, COL_THUMB, THUMB_OK, -1);
                g_object_unref(p);
            } else {
                GFile *f = g_file_get_child(t->dir, name);
                gtk_list_store_set(t->store, it, COL_THUMB, THUMB_PENDING, -1);
                thumbs_request(t->cancel, f, name, type, mtime, size,
                               prefs.icon_size > 128, on_thumb_done);
                g_object_unref(f);
            }
        }
        g_free(name);
        g_free(type);
    }
    g_array_free(rows, TRUE);
    return FALSE;
}

void
tab_request_thumbs(CrowTab *t)
{
    if (!t->thumb_idle && use_thumbs(t))
        t->thumb_idle = g_timeout_add_full(G_PRIORITY_LOW, 80, request_thumbs_idle, t, NULL);
}

static void
on_scrolled(GtkAdjustment *adj, CrowTab *t)
{
    tab_request_thumbs(t);
}

static void
on_iconview_size(GtkWidget *w, GtkAllocation *a, CrowTab *t)
{
    tab_request_thumbs(t);
}

/* ---- listado asíncrono ---------------------------------------------- */

static void
show_error(CrowTab *t, const char *msg)
{
    g_free(t->error);
    t->error = msg ? g_strdup(msg) : NULL;
    if (msg) {
        gtk_label_set_text(GTK_LABEL(t->errlabel), msg);
        gtk_widget_show(t->errbar);
    } else {
        gtk_widget_hide(t->errbar);
    }
}

static void
set_loading(CrowTab *t, gboolean on)
{
    t->loading = on;
    if (on) {
        gtk_widget_show(t->spinner);
        gtk_spinner_start(GTK_SPINNER(t->spinner));
    } else {
        gtk_spinner_stop(GTK_SPINNER(t->spinner));
        gtk_widget_hide(t->spinner);
    }
}

static void next_files_ready(GObject *src, GAsyncResult *res, gpointer data);

/* El GCancellable es el que conecta las llamadas con su pestaña: si la
 * pestaña se cerró o cambió de carpeta, quedó cancelado y no se toca. */
static CrowTab *
tab_from_cancel(GCancellable *c)
{
    if (g_cancellable_is_cancelled(c))
        return NULL;
    return g_object_get_data(G_OBJECT(c), "tab");
}

static void
finish_loading(CrowTab *t)
{
    set_loading(t, FALSE);
    tab_request_thumbs(t);
    if (t->select_after) {
        select_name(t, t->select_after);
        g_free(t->select_after);
        t->select_after = NULL;
    }
    crow_window_tab_changed(t->win, t);
}

static void
next_files_ready(GObject *src, GAsyncResult *res, gpointer data)
{
    GFileEnumerator *en = G_FILE_ENUMERATOR(src);
    GCancellable    *c = data;
    CrowTab         *t = tab_from_cancel(c);
    GError          *err = NULL;
    GList           *list, *l;

    list = g_file_enumerator_next_files_finish(en, res, &err);
    if (!t) {
        g_list_free_full(list, g_object_unref);
        g_clear_error(&err);
        g_object_unref(en);
        g_object_unref(c);
        return;
    }
    for (l = list; l; l = l->next)
        upsert(t, l->data);
    g_list_free_full(list, g_object_unref);

    if (err) {
        show_error(t, err->message);
        g_error_free(err);
    }
    if (list && !err) {
        crow_window_update_status(t->win);
        tab_request_thumbs(t);
        g_file_enumerator_next_files_async(en, BATCH, G_PRIORITY_DEFAULT, c,
                                           next_files_ready, c);
        return;
    }
    g_file_enumerator_close_async(en, G_PRIORITY_DEFAULT, NULL, NULL, NULL);
    g_object_unref(en);
    finish_loading(t);
    g_object_unref(c);
}

static void
enumerate_ready(GObject *src, GAsyncResult *res, gpointer data)
{
    GCancellable    *c = data;
    CrowTab         *t = tab_from_cancel(c);
    GError          *err = NULL;
    GFileEnumerator *en = g_file_enumerate_children_finish(G_FILE(src), res, &err);

    if (!t) {
        if (en)
            g_object_unref(en);
        g_clear_error(&err);
        g_object_unref(c);
        return;
    }
    if (!en) {
        char *disp = display_path(t->dir);
        char *msg;
        if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED))
            msg = g_strdup_printf(_("You don't have permission to open “%s”."), disp);
        else if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
            msg = g_strdup_printf(_("“%s” doesn't exist."), disp);
        else
            msg = g_strdup_printf(_("Could not open “%s”: %s"), disp, err->message);
        show_error(t, msg);
        g_free(msg);
        g_free(disp);
        g_error_free(err);
        finish_loading(t);
        g_object_unref(c);
        return;
    }
    g_file_enumerator_next_files_async(en, BATCH, G_PRIORITY_DEFAULT, c, next_files_ready, c);
}

/* ---- monitor de cambios --------------------------------------------- */

static void
query_ready(GObject *src, GAsyncResult *res, gpointer data)
{
    GCancellable *c = data;
    CrowTab      *t = tab_from_cancel(c);
    GFileInfo    *info = g_file_query_info_finish(G_FILE(src), res, NULL);

    if (t) {
        if (info) {
            upsert(t, info);
        } else {
            char *name = g_file_get_basename(G_FILE(src));
            remove_name(t, name);
            g_free(name);
        }
        crow_window_update_status(t->win);
        tab_request_thumbs(t);
    }
    if (info)
        g_object_unref(info);
    g_object_unref(c);
}

static void
monitor_changed(GFileMonitor *mon, GFile *file, GFile *other, GFileMonitorEvent ev, gpointer data)
{
    CrowTab *t = data;
    char    *name;

    if (!t->cancel || !g_file_has_parent(file, t->dir))
        return;
    switch (ev) {
    case G_FILE_MONITOR_EVENT_DELETED:
        name = g_file_get_basename(file);
        remove_name(t, name);
        g_free(name);
        crow_window_update_status(t->win);
        break;
    case G_FILE_MONITOR_EVENT_CREATED:
    case G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT:
    case G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED:
        g_file_query_info_async(file, LIST_ATTRS, G_FILE_QUERY_INFO_NONE, G_PRIORITY_DEFAULT,
                                t->cancel, query_ready, g_object_ref(t->cancel));
        break;
    default:
        break;
    }
}

static void
stop_listing(CrowTab *t)
{
    if (t->cancel) {
        thumbs_forget(t->cancel);
        g_cancellable_cancel(t->cancel);
        g_object_unref(t->cancel);
        t->cancel = NULL;
    }
    if (t->monitor) {
        g_signal_handlers_disconnect_by_data(t->monitor, t);
        g_file_monitor_cancel(t->monitor);
        g_object_unref(t->monitor);
        t->monitor = NULL;
    }
}

static void
load(CrowTab *t)
{
    stop_listing(t);
    g_hash_table_remove_all(t->rows);
    gtk_list_store_clear(t->store);
    t->n_items = t->n_hidden = 0;
    t->total_size = 0;
    show_error(t, NULL);

    t->cancel = g_cancellable_new();
    g_object_set_data(G_OBJECT(t->cancel), "tab", t);
    set_loading(t, TRUE);

    t->monitor = g_file_monitor_directory(t->dir, G_FILE_MONITOR_NONE, NULL, NULL);
    if (t->monitor)
        g_signal_connect(t->monitor, "changed", G_CALLBACK(monitor_changed), t);

    g_file_enumerate_children_async(t->dir, LIST_ATTRS, G_FILE_QUERY_INFO_NONE,
                                    G_PRIORITY_DEFAULT, t->cancel, enumerate_ready,
                                    g_object_ref(t->cancel));
    crow_window_tab_changed(t->win, t);
}

/* ---- navegación ----------------------------------------------------- */

void
tab_go(CrowTab *t, GFile *dir, gboolean add_history)
{
    if (t->dir && g_file_equal(t->dir, dir)) {
        tab_reload(t);
        return;
    }
    if (add_history && t->dir) {
        t->back = g_list_prepend(t->back, g_object_ref(t->dir));
        g_list_free_full(t->forward, g_object_unref);
        t->forward = NULL;
    }
    g_free(t->select_after);
    t->select_after = NULL;
    /* al subir, queda seleccionada la carpeta de la que se vino */
    if (t->dir && g_file_has_parent(t->dir, dir))
        t->select_after = g_file_get_basename(t->dir);
    if (t->dir)
        g_object_unref(t->dir);
    t->dir = g_object_ref(dir);
    if (t->filter_raw)   /* el filtro es de esa carpeta: al irse, se quita */
        tab_set_filter(t, NULL);
    load(t);
}

void
tab_reload(CrowTab *t)
{
    GList *sel = tab_selected_files(t);
    if (sel) {
        g_free(t->select_after);
        t->select_after = g_file_get_basename(sel->data);
    }
    g_list_free_full(sel, g_object_unref);
    load(t);
}

void
tab_back(CrowTab *t)
{
    GFile *f;
    if (!t->back)
        return;
    f = t->back->data;
    t->back = g_list_delete_link(t->back, t->back);
    t->forward = g_list_prepend(t->forward, g_object_ref(t->dir));
    tab_go(t, f, FALSE);
    g_object_unref(f);
}

void
tab_forward(CrowTab *t)
{
    GFile *f;
    if (!t->forward)
        return;
    f = t->forward->data;
    t->forward = g_list_delete_link(t->forward, t->forward);
    t->back = g_list_prepend(t->back, g_object_ref(t->dir));
    tab_go(t, f, FALSE);
    g_object_unref(f);
}

void
tab_up(CrowTab *t)
{
    GFile *p = g_file_get_parent(t->dir);
    if (p) {
        tab_go(t, p, TRUE);
        g_object_unref(p);
    }
}

char *
tab_title(CrowTab *t)
{
    char *path = g_file_get_path(t->dir);
    char *res;

    if (path && g_str_equal(path, "/"))
        res = g_strdup("/");
    else if (path && g_str_equal(path, g_get_home_dir()))
        res = g_strdup(_("Home"));
    else if (g_file_has_uri_scheme(t->dir, "trash"))
        res = g_strdup(_("Trash"));
    else {
        char *base = g_file_get_basename(t->dir);
        res = base ? g_filename_display_name(base) : display_path(t->dir);
        g_free(base);
    }
    g_free(path);
    return res;
}

/* ---- selección ------------------------------------------------------ */

static GList *
selected_paths(CrowTab *t)
{
    if (t->iconview)
        return gtk_icon_view_get_selected_items(GTK_ICON_VIEW(t->iconview));
    if (t->treeview) {
        GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(t->treeview));
        return gtk_tree_selection_get_selected_rows(s, NULL);
    }
    return NULL;
}

GList *
tab_selected_files(CrowTab *t)
{
    GList *paths = selected_paths(t), *l, *res = NULL;

    for (l = paths; l; l = l->next) {
        GtkTreeIter it;
        char       *name;
        if (gtk_tree_model_get_iter(t->filter, &it, l->data)) {
            gtk_tree_model_get(t->filter, &it, COL_FILENAME, &name, -1);
            res = g_list_prepend(res, g_file_get_child(t->dir, name));
            g_free(name);
        }
    }
    g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
    return g_list_reverse(res);
}

int
tab_selection_info(CrowTab *t, goffset *size)
{
    GList *paths = selected_paths(t), *l;
    int    n = 0;

    *size = 0;
    for (l = paths; l; l = l->next) {
        GtkTreeIter it;
        gint64      s;
        gboolean    dir;
        if (gtk_tree_model_get_iter(t->filter, &it, l->data)) {
            gtk_tree_model_get(t->filter, &it, COL_SIZE, &s, COL_IS_DIR, &dir, -1);
            if (!dir)
                *size += s;
            n++;
        }
    }
    g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
    return n;
}

void
tab_select_all(CrowTab *t)
{
    if (t->iconview)
        gtk_icon_view_select_all(GTK_ICON_VIEW(t->iconview));
    else if (t->treeview)
        gtk_tree_selection_select_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(t->treeview)));
}

void
tab_select_when_ready(CrowTab *t, const char *name)
{
    if (!name)
        return;
    if (g_hash_table_contains(t->rows, name)) {
        select_name(t, name);
        return;
    }
    g_free(t->pending_select);   /* llega con el monitor de cambios */
    t->pending_select = g_strdup(name);
}

/* El tipo común de lo elegido (NULL si hay de varios tipos). */
char *
tab_selection_type(CrowTab *t, gboolean *has_dir, gboolean *has_file)
{
    GList *paths = selected_paths(t), *l;
    char  *type = NULL;
    gboolean mixed = FALSE;

    *has_dir = *has_file = FALSE;
    for (l = paths; l; l = l->next) {
        GtkTreeIter it;
        gboolean    dir;
        char       *ty;
        if (!gtk_tree_model_get_iter(t->filter, &it, l->data))
            continue;
        gtk_tree_model_get(t->filter, &it, COL_IS_DIR, &dir, COL_TYPE, &ty, -1);
        if (dir)
            *has_dir = TRUE;
        else
            *has_file = TRUE;
        if (!type)
            type = ty;
        else {
            if (!g_str_equal(type, ty))
                mixed = TRUE;
            g_free(ty);
        }
    }
    g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
    if (mixed) {
        g_free(type);
        type = NULL;
    }
    return type;
}

static void
select_name(CrowTab *t, const char *name)
{
    GtkTreeIter *it = g_hash_table_lookup(t->rows, name);
    GtkTreeIter  fit;
    GtkTreePath *p;

    if (!it || !gtk_tree_model_filter_convert_child_iter_to_iter(
                   GTK_TREE_MODEL_FILTER(t->filter), &fit, it))
        return;
    p = gtk_tree_model_get_path(t->filter, &fit);
    if (t->iconview) {
        gtk_icon_view_unselect_all(GTK_ICON_VIEW(t->iconview));
        gtk_icon_view_select_path(GTK_ICON_VIEW(t->iconview), p);
        gtk_icon_view_set_cursor(GTK_ICON_VIEW(t->iconview), p, NULL, FALSE);
        gtk_icon_view_scroll_to_path(GTK_ICON_VIEW(t->iconview), p, FALSE, 0, 0);
    } else if (t->treeview) {
        gtk_tree_view_set_cursor(GTK_TREE_VIEW(t->treeview), p, NULL, FALSE);
        gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(t->treeview), p, NULL, FALSE, 0, 0);
    }
    gtk_tree_path_free(p);
}

void
tab_focus(CrowTab *t)
{
    if (t->iconview)
        gtk_widget_grab_focus(t->iconview);
    else if (t->treeview)
        gtk_widget_grab_focus(t->treeview);
}

/* ---- abrir ---------------------------------------------------------- */

static void
activate_file(CrowTab *t, GFile *f, gboolean new_tab, gboolean single)
{
    GtkWindow *parent = GTK_WINDOW(t->win->win);
    GFileInfo *info;
    GError    *err = NULL;
    GFileType  ft;

    /* acá sí se averigua el tipo real (mirando el contenido) */
    info = g_file_query_info(f, G_FILE_ATTRIBUTE_STANDARD_TYPE ","
                             G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE ","
                             G_FILE_ATTRIBUTE_STANDARD_TARGET_URI ","
                             G_FILE_ATTRIBUTE_ACCESS_CAN_EXECUTE,
                             G_FILE_QUERY_INFO_NONE, NULL, &err);
    if (!info) {
        error_dialog(parent, _("Could not open the file"), err->message);
        g_error_free(err);
        return;
    }
    ft = g_file_info_get_file_type(info);
    if (ft == G_FILE_TYPE_DIRECTORY || ft == G_FILE_TYPE_MOUNTABLE ||
        ft == G_FILE_TYPE_SHORTCUT) {
        const char *target = g_file_info_get_attribute_string(info,
                                 G_FILE_ATTRIBUTE_STANDARD_TARGET_URI);
        GFile *dir = target ? g_file_new_for_uri(target) : g_object_ref(f);
        if (new_tab || !single)
            crow_window_add_tab(t->win, dir, FALSE);
        else
            tab_go(t, dir, TRUE);
        g_object_unref(dir);
    } else {
        open_file(parent, f, info);
    }
    g_object_unref(info);
}

void
tab_activate_selection(CrowTab *t, gboolean new_tab)
{
    GList *files = tab_selected_files(t), *l;
    int    n = g_list_length(files);

    if (n > 8) {   /* abrir 200 fotos de golpe no suele ser la idea */
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(t->win->win),
            GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_QUESTION,
            GTK_BUTTONS_OK_CANCEL, ngettext("Open %d item?", "Open %d items?", n), n);
        int r = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        if (r != GTK_RESPONSE_OK) {
            g_list_free_full(files, g_object_unref);
            return;
        }
    }
    for (l = files; l; l = l->next)
        activate_file(t, l->data, new_tab, n == 1);
    g_list_free_full(files, g_object_unref);
}

/* ---- vistas --------------------------------------------------------- */

static void
on_item_activated(GtkIconView *iv, GtkTreePath *p, CrowTab *t)
{
    tab_activate_selection(t, FALSE);
}

static void
on_row_activated(GtkTreeView *tv, GtkTreePath *p, GtkTreeViewColumn *c, CrowTab *t)
{
    tab_activate_selection(t, FALSE);
}

static void
on_selection_changed(gpointer w, CrowTab *t)
{
    crow_window_update_status(t->win);
}

/* Clic derecho: si el elemento no estaba elegido, queda elegido solo él;
 * sobre el fondo, se deselecciona todo y sale el menú de la carpeta. */
static gboolean
popup_at(CrowTab *t, GtkWidget *w, GdkEventButton *ev)
{
    GtkTreePath *p = NULL;
    gboolean     on_item;

    if (t->iconview)
        p = gtk_icon_view_get_path_at_pos(GTK_ICON_VIEW(w), (int)ev->x, (int)ev->y);
    else
        gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y,
                                      &p, NULL, NULL, NULL);
    on_item = p != NULL;
    gtk_widget_grab_focus(w);
    if (t->iconview) {
        GtkIconView *iv = GTK_ICON_VIEW(w);
        if (!p)
            gtk_icon_view_unselect_all(iv);
        else if (!gtk_icon_view_path_is_selected(iv, p)) {
            gtk_icon_view_unselect_all(iv);
            gtk_icon_view_select_path(iv, p);
            gtk_icon_view_set_cursor(iv, p, NULL, FALSE);
        }
    } else {
        GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(w));
        if (!p)
            gtk_tree_selection_unselect_all(sel);
        else if (!gtk_tree_selection_path_is_selected(sel, p)) {
            gtk_tree_selection_unselect_all(sel);
            gtk_tree_view_set_cursor(GTK_TREE_VIEW(w), p, NULL, FALSE);
        }
    }
    if (p)
        gtk_tree_path_free(p);
    crow_window_update_actions(t->win);
    crow_window_popup(t->win, ev, on_item);
    return TRUE;
}

/* tecla Menú o Mayús+F10 */
static gboolean
on_popup_menu(GtkWidget *w, CrowTab *t)
{
    goffset size;
    crow_window_update_actions(t->win);
    crow_window_popup(t->win, NULL, tab_selection_info(t, &size) > 0);
    return TRUE;
}

/* clic del medio sobre una carpeta: la abre en una pestaña nueva */
static gboolean
on_button_press(GtkWidget *w, GdkEventButton *ev, CrowTab *t)
{
    GtkTreePath *p = NULL;
    GtkTreeIter  it;
    gboolean     is_dir;
    char        *name;

    if (ev->type == GDK_BUTTON_PRESS && ev->button == 3)
        return popup_at(t, w, ev);
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 2)
        return FALSE;
    if (t->iconview)
        p = gtk_icon_view_get_path_at_pos(GTK_ICON_VIEW(w), (int)ev->x, (int)ev->y);
    else
        gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y,
                                      &p, NULL, NULL, NULL);
    if (!p)
        return FALSE;
    if (gtk_tree_model_get_iter(t->filter, &it, p)) {
        gtk_tree_model_get(t->filter, &it, COL_IS_DIR, &is_dir, COL_FILENAME, &name, -1);
        if (is_dir) {
            GFile *f = g_file_get_child(t->dir, name);
            crow_window_add_tab(t->win, f, FALSE);
            g_object_unref(f);
        }
        g_free(name);
    }
    gtk_tree_path_free(p);
    return TRUE;
}

static void
on_header_clicked(GtkTreeViewColumn *col, CrowTab *t)
{
    SortKey key = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(col), "sort-key"));

    if (key == prefs.sort)
        crow_window_set_sort(t->win, key, !prefs.sort_desc);
    else   /* fechas y tamaños: lo más nuevo o más grande arriba */
        crow_window_set_sort(t->win, key, key == SORT_MTIME || key == SORT_SIZE);
}

static void
on_col_width(GtkTreeViewColumn *col, GParamSpec *ps, gpointer data)
{
    SortKey key = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(col), "sort-key"));
    int     w = gtk_tree_view_column_get_width(col);
    if (w > 0)
        prefs.col_width[key] = w;
}

static GtkWidget *
make_treeview(CrowTab *t)
{
    GtkWidget         *tv = gtk_tree_view_new_with_model(t->filter);
    GtkCellRenderer   *r;
    GtkTreeViewColumn *c;
    static const struct { const char *title; int col; float xalign; } cols[N_SORTS] = {
        { N_("Name"),     COL_NAME,      0.0 },
        { N_("Size"),     COL_SIZE_STR,  1.0 },
        { N_("Type"),     COL_TYPE_STR,  0.0 },
        { N_("Modified"), COL_MTIME_STR, 0.0 },
    };
    int i;

    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(tv), TRUE);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(tv), COL_NAME);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)),
                                GTK_SELECTION_MULTIPLE);
    gtk_tree_view_set_rubber_banding(GTK_TREE_VIEW(tv), TRUE);

    for (i = 0; i < N_SORTS; i++) {
        c = gtk_tree_view_column_new();
        gtk_tree_view_column_set_title(c, _(cols[i].title));
        if (i == SORT_NAME) {
            r = gtk_cell_renderer_pixbuf_new();
            gtk_tree_view_column_pack_start(c, r, FALSE);
            gtk_tree_view_column_add_attribute(c, r, "pixbuf", COL_ICON);
            gtk_tree_view_column_set_expand(c, TRUE);
        }
        r = gtk_cell_renderer_text_new();
        g_object_set(r, "xalign", cols[i].xalign, NULL);
        if (i == SORT_NAME)
            g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
        gtk_tree_view_column_pack_start(c, r, TRUE);
        gtk_tree_view_column_add_attribute(c, r, "text", cols[i].col);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
        gtk_tree_view_column_set_fixed_width(c, prefs.col_width[i]);
        gtk_tree_view_column_set_clickable(c, TRUE);
        g_object_set_data(G_OBJECT(c), "sort-key", GINT_TO_POINTER(i));
        g_signal_connect(c, "clicked", G_CALLBACK(on_header_clicked), t);
        g_signal_connect(c, "notify::width", G_CALLBACK(on_col_width), NULL);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
        t->cols[i] = c;
    }
    /* filas de alto fijo: mucho más rápido con miles de archivos */
    gtk_tree_view_set_fixed_height_mode(GTK_TREE_VIEW(tv), TRUE);

    g_signal_connect(tv, "row-activated", G_CALLBACK(on_row_activated), t);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), "changed",
                     G_CALLBACK(on_selection_changed), t);
    g_signal_connect(tv, "button-press-event", G_CALLBACK(on_button_press), t);
    g_signal_connect(tv, "popup-menu", G_CALLBACK(on_popup_menu), t);
    tab_setup_dnd(t, tv);
    return tv;
}

static GtkWidget *
make_iconview(CrowTab *t, gboolean compact)
{
    GtkWidget *iv = gtk_icon_view_new_with_model(t->filter);

    gtk_icon_view_set_selection_mode(GTK_ICON_VIEW(iv), GTK_SELECTION_MULTIPLE);
    if (compact) {
        /* compacta: ícono chico y el nombre al lado, cortado con "…" */
        GtkCellRenderer *pr = gtk_cell_renderer_pixbuf_new();
        GtkCellRenderer *tr = gtk_cell_renderer_text_new();
        gtk_icon_view_set_item_orientation(GTK_ICON_VIEW(iv), GTK_ORIENTATION_HORIZONTAL);
        gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(iv), pr, FALSE);
        gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(iv), pr, "pixbuf", COL_ICON);
        gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(iv), tr, TRUE);
        gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(iv), tr, "text", COL_NAME);
    } else {
        /* íconos: las columnas propias de GtkIconView, que centran el
         * nombre debajo del ícono o la miniatura */
        gtk_icon_view_set_item_orientation(GTK_ICON_VIEW(iv), GTK_ORIENTATION_VERTICAL);
        gtk_icon_view_set_pixbuf_column(GTK_ICON_VIEW(iv), COL_ICON);
        gtk_icon_view_set_text_column(GTK_ICON_VIEW(iv), COL_NAME);
    }
    gtk_icon_view_set_tooltip_column(GTK_ICON_VIEW(iv), -1);

    g_signal_connect(iv, "item-activated", G_CALLBACK(on_item_activated), t);
    g_signal_connect(iv, "selection-changed", G_CALLBACK(on_selection_changed), t);
    g_signal_connect(iv, "button-press-event", G_CALLBACK(on_button_press), t);
    g_signal_connect(iv, "popup-menu", G_CALLBACK(on_popup_menu), t);
    tab_setup_dnd(t, iv);
    g_signal_connect_after(iv, "size-allocate", G_CALLBACK(on_iconview_size), t);
    return iv;
}

void
tab_set_view(CrowTab *t, ViewMode mode)
{
    GList   *sel = NULL;
    gboolean had_focus = FALSE;
    GtkWidget *old = t->iconview ? t->iconview : t->treeview;

    if (old && t->mode == mode)
        return;
    if (old) {
        sel = tab_selected_files(t);
        had_focus = gtk_widget_has_focus(old);
        gtk_widget_destroy(old);
        t->iconview = t->treeview = NULL;
    }
    t->mode = mode;
    /* en las vistas de íconos los elementos se reacomodan al ancho:
     * sin barra horizontal */
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(t->scroll),
                                   mode == VIEW_DETAILS ? GTK_POLICY_AUTOMATIC : GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    if (mode == VIEW_DETAILS) {
        t->treeview = make_treeview(t);
        gtk_container_add(GTK_CONTAINER(t->scroll), t->treeview);
    } else {
        t->iconview = make_iconview(t, mode == VIEW_COMPACT);
        gtk_container_add(GTK_CONTAINER(t->scroll), t->iconview);
    }
    tab_apply_icon_size(t);
    tab_apply_sort(t);
    gtk_widget_show(t->iconview ? t->iconview : t->treeview);

    if (sel) {   /* la selección pasa de una vista a la otra */
        char *name = g_file_get_basename(sel->data);
        select_name(t, name);
        g_free(name);
        g_list_free_full(sel, g_object_unref);
    }
    if (had_focus)
        tab_focus(t);
}

/* ---- crear y destruir ----------------------------------------------- */

CrowTab *
tab_new(CrowWindow *w, GFile *dir)
{
    CrowTab   *t = g_new0(CrowTab, 1);
    GtkWidget *content;
    int        i;

    t->win = w;
    t->store = gtk_list_store_new(N_COLS,
                                  GDK_TYPE_PIXBUF, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                  G_TYPE_BOOLEAN, G_TYPE_BOOLEAN,
                                  G_TYPE_INT64, G_TYPE_STRING,
                                  G_TYPE_STRING, G_TYPE_STRING,
                                  G_TYPE_INT64, G_TYPE_STRING, G_TYPE_ICON, G_TYPE_INT);
    for (i = 0; i < N_SORTS; i++)
        gtk_tree_sortable_set_sort_func(GTK_TREE_SORTABLE(t->store), i, cmp_rows,
                                        GINT_TO_POINTER(i), NULL);
    t->filter = gtk_tree_model_filter_new(GTK_TREE_MODEL(t->store), NULL);
    gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(t->filter),
                                           row_visible, t, NULL);
    t->rows = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, free_iter);

    t->page = gtk_vbox_new(FALSE, 0);

    t->errbar = gtk_info_bar_new();
    gtk_info_bar_set_message_type(GTK_INFO_BAR(t->errbar), GTK_MESSAGE_WARNING);
    t->errlabel = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(t->errlabel), TRUE);
    gtk_misc_set_alignment(GTK_MISC(t->errlabel), 0, 0.5);
    content = gtk_info_bar_get_content_area(GTK_INFO_BAR(t->errbar));
    gtk_container_add(GTK_CONTAINER(content), t->errlabel);
    gtk_widget_show(t->errlabel);
    gtk_widget_set_no_show_all(t->errbar, TRUE);
    gtk_box_pack_start(GTK_BOX(t->page), t->errbar, FALSE, FALSE, 0);

    t->scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(t->scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(t->scroll), GTK_SHADOW_IN);
    gtk_box_pack_start(GTK_BOX(t->page), t->scroll, TRUE, TRUE, 0);
    t->vadj = g_object_ref(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(t->scroll)));
    g_signal_connect(t->vadj, "value-changed", G_CALLBACK(on_scrolled), t);
    gtk_widget_show_all(t->page);

    /* etiqueta de la pestaña: ruedita mientras lista + nombre + botón ✕ */
    t->label_box = gtk_hbox_new(FALSE, 4);
    t->spinner = gtk_spinner_new();
    gtk_widget_set_size_request(t->spinner, 12, 12);
    gtk_widget_set_no_show_all(t->spinner, TRUE);
    t->label = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(t->label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(t->label), 22);
    gtk_box_pack_start(GTK_BOX(t->label_box), t->spinner, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(t->label_box), t->label, TRUE, TRUE, 0);

    t->mode = N_VIEWS;   /* todavía ninguna */
    tab_set_view(t, prefs.view);
    tab_go(t, dir, FALSE);
    return t;
}

void
tab_free(CrowTab *t)
{
    if (t->thumb_idle)
        g_source_remove(t->thumb_idle);
    g_signal_handlers_disconnect_by_data(t->vadj, t);
    g_object_unref(t->vadj);
    stop_listing(t);
    g_list_free_full(t->back, g_object_unref);
    g_list_free_full(t->forward, g_object_unref);
    g_hash_table_destroy(t->rows);
    g_object_unref(t->filter);
    g_object_unref(t->store);
    if (t->dir)
        g_object_unref(t->dir);
    g_free(t->select_after);
    g_free(t->pending_select);
    g_free(t->error);
    g_free(t->filter_raw);
    g_free(t->filter_key);
    g_free(t);
}
