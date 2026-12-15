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

#define LIST_ATTRS CROW_LIST_ATTRS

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
/* El archivo de una fila. En una carpeta, el nombre; en una búsqueda, la
 * ruta relativa a donde se buscó ("Fotos/2024/luna.jpg"). */
GFile *
tab_file(CrowTab *t, const char *name)
{
    return t->find ? g_file_resolve_relative_path(t->dir, name) : g_file_get_child(t->dir, name);
}

static GdkPixbuf *
cached_thumb(CrowTab *t, const char *name, gint64 mtime)
{
    GFile     *f = tab_file(t, name);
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

/* Llena la fila. Si es nueva (it_new), se inserta de una sola vez con
 * todos los valores: con el modelo ordenado y la vista conectada, un
 * insert seguido de un set reordena y avisa a la vista dos veces. */
static void
set_row_full(CrowTab *t, GtkTreeIter *it, GFileInfo *info, gboolean is_new)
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

    {
        static int cols[N_COLS] = {
            COL_ICON, COL_NAME, COL_FILENAME, COL_COLLATE, COL_IS_DIR, COL_HIDDEN, COL_SIZE,
            COL_SIZE_STR, COL_TYPE, COL_TYPE_STR, COL_MTIME, COL_MTIME_STR, COL_GICON, COL_THUMB,
            COL_FOLDER,
        };
        GValue v[N_COLS];
        int    i;

        memset(v, 0, sizeof v);
        g_value_init(&v[0], GDK_TYPE_PIXBUF);   g_value_set_object(&v[0], pix);
        g_value_init(&v[1], G_TYPE_STRING);     g_value_set_static_string(&v[1], disp);
        g_value_init(&v[2], G_TYPE_STRING);     g_value_set_static_string(&v[2], name);
        g_value_init(&v[3], G_TYPE_STRING);     g_value_set_static_string(&v[3], folded);
        g_value_init(&v[4], G_TYPE_BOOLEAN);    g_value_set_boolean(&v[4], is_dir);
        g_value_init(&v[5], G_TYPE_BOOLEAN);    g_value_set_boolean(&v[5], hidden);
        g_value_init(&v[6], G_TYPE_INT64);      g_value_set_int64(&v[6], is_dir ? 0 : size);
        g_value_init(&v[7], G_TYPE_STRING);     g_value_set_static_string(&v[7], size_str);
        g_value_init(&v[8], G_TYPE_STRING);
        g_value_set_static_string(&v[8], is_dir ? "inode/directory" : (type ? type : ""));
        g_value_init(&v[9], G_TYPE_STRING);
        g_value_set_static_string(&v[9], is_dir ? _("Folder") : type_description(type));
        g_value_init(&v[10], G_TYPE_INT64);     g_value_set_int64(&v[10], mtime);
        g_value_init(&v[11], G_TYPE_STRING);    g_value_set_static_string(&v[11], time_str);
        g_value_init(&v[12], G_TYPE_ICON);      g_value_set_object(&v[12], gicon);
        g_value_init(&v[13], G_TYPE_INT);       g_value_set_int(&v[13], tstate);
        g_value_init(&v[14], G_TYPE_STRING);
        if (t->find) {   /* la carpeta del resultado, relativa a donde se buscó */
            char *d = g_path_get_dirname(name);
            g_value_take_string(&v[14], g_str_equal(d, ".") ? g_strdup(".") : g_filename_display_name(d));
            g_free(d);
        }
        if (is_new)
            gtk_list_store_insert_with_valuesv(t->store, it, -1, cols, v, N_COLS);
        else
            gtk_list_store_set_valuesv(t->store, it, cols, v, N_COLS);
        for (i = 0; i < N_COLS; i++)
            g_value_unset(&v[i]);
    }
    g_object_unref(pix);
    g_object_unref(gicon);
    g_free(folded);
    g_free(size_str);
    g_free(time_str);
}

static void
set_row(CrowTab *t, GtkTreeIter *it, GFileInfo *info)
{
    set_row_full(t, it, info, FALSE);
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
        set_row_full(t, &iter, info, TRUE);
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

    if (t->detached)   /* se ordena una sola vez, al conectar (attach_model) */
        goto indicators;
    /* se fuerza un reordenamiento aunque la columna sea la misma */
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(t->store),
                                         GTK_TREE_SORTABLE_UNSORTED_SORT_COLUMN_ID,
                                         GTK_SORT_ASCENDING);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(t->store), prefs.sort,
                                         GTK_SORT_ASCENDING);
indicators:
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

    if (!prefs.show_hidden && !t->find) {   /* en una búsqueda lo decide la búsqueda */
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

/* Medidas como las de PCManFM, en tres densidades (Ver → Espaciado):
 * compacto, normal y amplio. El ancho de la etiqueta es el ícono más
 * 24/40/56 px (con miniaturas grandes, poco más que la miniatura), el
 * nombre en dos o tres renglones, y la separación mínima entre filas y
 * columnas crece con la densidad. El espacio que sobra a la derecha se
 * reparte entre las columnas (exo_icon_view_set_justify_columns). El
 * ícono tiene tamaño fijo: una miniatura que llega no cambia la grilla. */
static void
setup_iconview_geometry(CrowTab *t)
{
    static const struct { int label, row_min, row_div, row_max, col, margin, spacing, lines, cpad; } dens[3] = {
        { 24, 0, 16,  4,  2, 4, 0, 2, 0 },   /* compacto */
        { 40, 2,  8, 12,  4, 6, 2, 2, 2 },   /* normal (el de PCManFM) */
        { 56, 6,  6, 20, 12, 10, 4, 3, 6 },  /* amplio */
    };
    ExoIconView     *iv = EXO_ICON_VIEW(t->iconview);
    GtkCellRenderer *pix = g_object_get_data(G_OBJECT(iv), "crow-pix");
    GtkCellRenderer *text = g_object_get_data(G_OBJECT(iv), "crow-text");
    int              size = current_icon_size(t), w;
    int              d = CLAMP(prefs.density, 0, 2);

    if (t->mode == VIEW_COMPACT) {
        gtk_cell_renderer_set_fixed_size(pix, size + 4, size + 4);
        g_object_set(text, "wrap-width", 200, "max-lines", 1, "xalign", 0.0, "yalign", 0.5,
                     "alignment", PANGO_ALIGN_LEFT, "xpad", 2, NULL);
        exo_icon_view_set_row_spacing(iv, dens[d].cpad);
        exo_icon_view_set_column_spacing(iv, 4 + 4 * dens[d].cpad);
        exo_icon_view_set_margin(iv, dens[d].margin);
        exo_icon_view_set_spacing(iv, 4);
    } else {
        w = size < 96 ? size + dens[d].label : size + dens[d].label / 2;
        /* la celda del ícono, un poco más ancha que el dibujo (12 px de cada
         * lado): un clic apenas al costado también agarra el archivo y se
         * puede arrastrar sin apuntar justo; más allá, entre un archivo y
         * otro, queda lugar libre para empezar un rectángulo de selección */
        gtk_cell_renderer_set_fixed_size(pix, MIN(MAX(size, w), size + 24) + 4, size + 4);
        g_object_set(text, "wrap-width", w,
                     "max-lines", size < 96 ? dens[d].lines : dens[d].lines + 1,
                     "wrap-mode", PANGO_WRAP_WORD_CHAR, "alignment", PANGO_ALIGN_CENTER,
                     "xalign", 0.5, "yalign", 0.0, "xpad", 2, "ypad", 1, NULL);
        exo_icon_view_set_row_spacing(iv, CLAMP(dens[d].row_min + size / dens[d].row_div,
                                                dens[d].row_min, dens[d].row_max));
        exo_icon_view_set_column_spacing(iv, dens[d].col);
        exo_icon_view_set_margin(iv, dens[d].margin);
        exo_icon_view_set_spacing(iv, dens[d].spacing);
    }
}

/* Cambió la densidad: la vista de íconos se reacomoda; la detallada, con
 * alto de fila fijo, se rehace. */
void
tab_apply_density(CrowTab *t)
{
    if (t->iconview) {
        setup_iconview_geometry(t);
    } else if (t->treeview) {
        ViewMode m = t->mode;
        t->mode = N_VIEWS;
        tab_set_view(t, m);
    }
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

/* Abrir con un solo clic o con doble clic, según la preferencia. */
void
tab_apply_click(CrowTab *t)
{
    if (t->iconview)
        exo_icon_view_set_single_click(EXO_ICON_VIEW(t->iconview), prefs.single_click);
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
        !exo_icon_view_get_visible_range(EXO_ICON_VIEW(t->iconview), &start, &end))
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
                GFile *f = tab_file(t, name);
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

static void attach_model(CrowTab *t);

static void
finish_loading(CrowTab *t)
{
    attach_model(t);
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

/* ---- modelo nuevo por listado ----------------------------------------- *
 *
 * Con miles de archivos, agregarlos de a uno con la vista conectada y la
 * lista ordenada es lentísimo: por cada uno se reordena y GtkIconView
 * rehace todo (crece al cuadrado: 7000 archivos, más de 12 segundos).
 * Por eso cada listado arma una lista nueva, desordenada y sin vista; al
 * terminar se ordena una sola vez y recién ahí se conecta. Si el listado
 * tarda (una carpeta de red), se conecta a los 400 ms y lo que falta va
 * apareciendo, ya en su lugar. */

static GtkListStore *
new_store(void)
{
    GtkListStore *st = gtk_list_store_new(N_COLS,
                                          GDK_TYPE_PIXBUF, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                          G_TYPE_BOOLEAN, G_TYPE_BOOLEAN,
                                          G_TYPE_INT64, G_TYPE_STRING,
                                          G_TYPE_STRING, G_TYPE_STRING,
                                          G_TYPE_INT64, G_TYPE_STRING, G_TYPE_ICON, G_TYPE_INT,
                                          G_TYPE_STRING);
    int i;
    for (i = 0; i < N_SORTS; i++)
        gtk_tree_sortable_set_sort_func(GTK_TREE_SORTABLE(st), i, cmp_rows, GINT_TO_POINTER(i), NULL);
    return st;
}

static void
set_views_model(CrowTab *t, GtkTreeModel *m)
{
    if (t->iconview)
        exo_icon_view_set_model(EXO_ICON_VIEW(t->iconview), m);
    if (t->treeview)
        gtk_tree_view_set_model(GTK_TREE_VIEW(t->treeview), m);
}

static void
detach_model(CrowTab *t)
{
    set_views_model(t, NULL);
    if (t->filter)
        g_object_unref(t->filter);
    if (t->store)
        g_object_unref(t->store);
    t->store = new_store();
    t->filter = gtk_tree_model_filter_new(GTK_TREE_MODEL(t->store), NULL);
    gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(t->filter), row_visible, t, NULL);
    t->detached = TRUE;
}

static void
attach_model(CrowTab *t)
{
    if (t->attach_id) {
        g_source_remove(t->attach_id);
        t->attach_id = 0;
    }
    if (!t->detached)
        return;
    t->detached = FALSE;
    tab_apply_sort(t);   /* una sola vez, sin nadie escuchando */
    set_views_model(t, t->filter);
    tab_apply_sort(t);   /* indicadores de la vista detallada */
}

static gboolean
attach_timeout(gpointer data)
{
    CrowTab *t = data;
    t->attach_id = 0;
    attach_model(t);
    tab_request_thumbs(t);
    return FALSE;
}

static void
load(CrowTab *t)
{
    stop_listing(t);
    g_hash_table_remove_all(t->rows);
    detach_model(t);
    if (t->attach_id)
        g_source_remove(t->attach_id);
    /* si leer la carpeta tarda, a los 400 ms se muestra lo que va habiendo
     * (el usuario prefiere verla cargar a esperar con la vista vacía) */
    t->attach_id = g_timeout_add(400, attach_timeout, t);
    t->n_items = t->n_hidden = 0;
    t->total_size = 0;
    show_error(t, NULL);

    t->cancel = g_cancellable_new();
    g_object_set_data(G_OBJECT(t->cancel), "tab", t);
    set_loading(t, TRUE);

    if (t->find) {   /* pestaña de búsqueda: sin monitor, los resultados llegan de find.c */
        g_free(t->find_status);
        t->find_status = g_strdup(_("searching…"));
        find_start(t);
        crow_window_tab_changed(t->win, t);
        return;
    }
    g_free(t->find_status);
    t->find_status = NULL;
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
    if (t->find) {   /* ir a una carpeta desde una búsqueda: vuelve a ser una pestaña común */
        find_free(t->find);
        t->find = NULL;
        t->mode = N_VIEWS;   /* rehacer la vista, sin la columna Carpeta */
        tab_set_view(t, prefs.view);
        if (t->dir && g_file_equal(t->dir, dir)) {
            load(t);
            return;
        }
    }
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
        t->select_after = t->find ? g_file_get_relative_path(t->dir, sel->data)
                                  : g_file_get_basename(sel->data);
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
    char *path, *res;

    if (t->find) {
        char *d = find_describe(t->find);
        res = g_strdup_printf(_("Search: %s"), d);
        g_free(d);
        return res;
    }
    path = g_file_get_path(t->dir);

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
        return exo_icon_view_get_selected_items(EXO_ICON_VIEW(t->iconview));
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
            res = g_list_prepend(res, tab_file(t, name));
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

/* Si hay exactamente un elemento elegido: su nombre, si es carpeta, su
 * tamaño y la descripción del tipo. Devuelve cuántos hay elegidos. */
int
tab_selection_single(CrowTab *t, char **name, gboolean *is_dir, goffset *size, char **type)
{
    GList      *paths = selected_paths(t);
    int         n = g_list_length(paths);
    GtkTreeIter it;

    *name = *type = NULL;
    if (n == 1 && gtk_tree_model_get_iter(t->filter, &it, paths->data)) {
        gint64 s;
        gtk_tree_model_get(t->filter, &it, COL_NAME, name, COL_IS_DIR, is_dir, COL_SIZE, &s,
                           COL_TYPE_STR, type, -1);
        *size = s;
    }
    g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
    return n;
}

void
tab_select_all(CrowTab *t)
{
    if (t->iconview)
        exo_icon_view_select_all(EXO_ICON_VIEW(t->iconview));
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

/* Los tipos distintos de los archivos elegidos (sin las carpetas). */
char **
tab_selection_types(CrowTab *t)
{
    GList     *paths = selected_paths(t), *l;
    GPtrArray *a = g_ptr_array_new();

    for (l = paths; l; l = l->next) {
        GtkTreeIter it;
        gboolean    dir;
        char       *ty;
        guint       i;
        if (!gtk_tree_model_get_iter(t->filter, &it, l->data))
            continue;
        gtk_tree_model_get(t->filter, &it, COL_IS_DIR, &dir, COL_TYPE, &ty, -1);
        for (i = 0; ty && !dir && i < a->len; i++)
            if (g_str_equal(a->pdata[i], ty))
                break;
        if (ty && !dir && i == a->len)
            g_ptr_array_add(a, ty);
        else
            g_free(ty);
    }
    g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
    g_ptr_array_add(a, NULL);
    return (char **)g_ptr_array_free(a, FALSE);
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
        exo_icon_view_unselect_all(EXO_ICON_VIEW(t->iconview));
        exo_icon_view_select_path(EXO_ICON_VIEW(t->iconview), p);
        exo_icon_view_set_cursor(EXO_ICON_VIEW(t->iconview), p, NULL, FALSE);
        exo_icon_view_scroll_to_path(EXO_ICON_VIEW(t->iconview), p, FALSE, 0, 0);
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
on_item_activated(ExoIconView *iv, GtkTreePath *p, CrowTab *t)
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

/* El elemento bajo un clic. ExoIconView recibe los clics en su ventana
 * interna, que se mueve con el scroll: hay que pasar a coordenadas del
 * widget. */
static GtkTreePath *
icon_path_at_event(GtkWidget *w, GdkEventButton *ev)
{
    int x = (int)ev->x, y = (int)ev->y;
    if (ev->window != gtk_widget_get_window(w))
        exo_icon_view_icon_to_widget_coords(EXO_ICON_VIEW(w), x, y, &x, &y);
    return exo_icon_view_get_path_at_pos(EXO_ICON_VIEW(w), x, y);
}

/* Clic derecho: si el elemento no estaba elegido, queda elegido solo él;
 * sobre el fondo, se deselecciona todo y sale el menú de la carpeta. */
static gboolean
popup_at(CrowTab *t, GtkWidget *w, GdkEventButton *ev)
{
    GtkTreePath *p = NULL;
    gboolean     on_item;

    if (t->iconview)
        p = icon_path_at_event(w, ev);
    else
        gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y,
                                      &p, NULL, NULL, NULL);
    on_item = p != NULL;
    gtk_widget_grab_focus(w);
    if (t->iconview) {
        ExoIconView *iv = EXO_ICON_VIEW(w);
        if (!p)
            exo_icon_view_unselect_all(iv);
        else if (!exo_icon_view_path_is_selected(iv, p)) {
            exo_icon_view_unselect_all(iv);
            exo_icon_view_select_path(iv, p);
            exo_icon_view_set_cursor(iv, p, NULL, FALSE);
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
    if (ev->button == 1 && t->treeview == w) {
        /* un solo clic en la vista detallada: se anota dónde, y se abre al
         * soltar si no se arrastró (con Ctrl o Mayús solo se elige) */
        if (t->click_path) {
            gtk_tree_path_free(t->click_path);
            t->click_path = NULL;
        }
        if (prefs.single_click && ev->type == GDK_BUTTON_PRESS &&
            !(ev->state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK)))
            gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y,
                                          &t->click_path, NULL, NULL, NULL);
        t->click_dragged = FALSE;
        /* con un solo clic, el doble clic no abre otra vez (ya se abrió con
         * el primero y lo que quedó bajo el puntero es otra cosa) */
        return prefs.single_click && ev->type == GDK_2BUTTON_PRESS;
    }
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 2)
        return FALSE;
    if (t->iconview)
        p = icon_path_at_event(w, ev);
    else
        gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y,
                                      &p, NULL, NULL, NULL);
    if (!p)
        return FALSE;
    if (gtk_tree_model_get_iter(t->filter, &it, p)) {
        gtk_tree_model_get(t->filter, &it, COL_IS_DIR, &is_dir, COL_FILENAME, &name, -1);
        if (is_dir) {
            GFile *f = tab_file(t, name);
            crow_window_add_tab(t->win, f, FALSE);
            g_object_unref(f);
        }
        g_free(name);
    }
    gtk_tree_path_free(p);
    return TRUE;
}

/* ---- el dibujo que acompaña al puntero al arrastrar varios ------------ */

/* cairo (ARGB premultiplicado) → GdkPixbuf (RGBA) */
static GdkPixbuf *
surface_to_pixbuf(cairo_surface_t *cs)
{
    int        w = cairo_image_surface_get_width(cs), h = cairo_image_surface_get_height(cs);
    int        ss = cairo_image_surface_get_stride(cs), x, y;
    guchar    *src = cairo_image_surface_get_data(cs);
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w, h);
    int        ds = gdk_pixbuf_get_rowstride(pb);
    guchar    *dst = gdk_pixbuf_get_pixels(pb);

    cairo_surface_flush(cs);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            guint32 v = *(guint32 *)(src + y * ss + x * 4);
            guchar  a = v >> 24, *d = dst + y * ds + x * 4;
            d[0] = a ? ((v >> 16) & 0xff) * 255 / a : 0;
            d[1] = a ? ((v >> 8) & 0xff) * 255 / a : 0;
            d[2] = a ? (v & 0xff) * 255 / a : 0;
            d[3] = a;
        }
    return pb;
}

/* Con varios elegidos, en vez del ícono de uno solo: hasta tres íconos
 * apilados, corridos, y un globito con la cantidad. Así se ve que se
 * arrastran todos. NULL si hay uno solo (queda el dibujo de siempre). */
static GdkPixbuf *
drag_stack_icon(CrowTab *t, int *hot_x, int *hot_y)
{
    GList           *paths = selected_paths(t), *l;
    int              n = g_list_length(paths), shown = MIN(n, 3), i, size, off, W, H, bw;
    GdkPixbuf       *icons[3] = { NULL, NULL, NULL }, *pb;
    cairo_surface_t *cs;
    cairo_t         *cr;
    PangoLayout     *lay;
    PangoFontDescription *fd;
    char             num[16];
    int              tw, th;

    if (n < 2) {
        g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
        return NULL;
    }
    size = MIN(current_icon_size(t), 64);
    off = MAX(size / 8, 4);
    for (l = paths, i = 0; l && i < shown; l = l->next, i++) {
        GtkTreeIter it;
        GdkPixbuf  *p = NULL;
        if (gtk_tree_model_get_iter(t->filter, &it, l->data))
            gtk_tree_model_get(t->filter, &it, COL_ICON, &p, -1);
        if (p && (gdk_pixbuf_get_width(p) > size || gdk_pixbuf_get_height(p) > size)) {
            double     k = (double)size / MAX(gdk_pixbuf_get_width(p), gdk_pixbuf_get_height(p));
            GdkPixbuf *q = gdk_pixbuf_scale_simple(p, MAX(1, gdk_pixbuf_get_width(p) * k),
                                                   MAX(1, gdk_pixbuf_get_height(p) * k),
                                                   GDK_INTERP_BILINEAR);
            g_object_unref(p);
            p = q;
        }
        icons[i] = p;
    }
    g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);

    g_snprintf(num, sizeof num, "%d", n);
    W = size + off * (shown - 1) + 14;
    H = size + off * (shown - 1) + 10;
    cs = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    cr = cairo_create(cs);
    /* de atrás para adelante: el primero elegido queda adelante, abajo a la izquierda */
    for (i = shown - 1; i >= 0; i--) {
        int x = off * i, y = 10 + off * (shown - 1 - i);
        if (!icons[i])
            continue;
        x += (size - gdk_pixbuf_get_width(icons[i])) / 2;
        y += (size - gdk_pixbuf_get_height(icons[i])) / 2;
        gdk_cairo_set_source_pixbuf(cr, icons[i], x, y);
        cairo_paint_with_alpha(cr, i == 0 ? 1.0 : 0.85);
        g_object_unref(icons[i]);
    }
    /* el globito con la cantidad, arriba a la derecha */
    lay = pango_cairo_create_layout(cr);
    fd = pango_font_description_from_string("Sans Bold 8");
    pango_layout_set_font_description(lay, fd);
    pango_layout_set_text(lay, num, -1);
    pango_layout_get_pixel_size(lay, &tw, &th);
    bw = MAX(tw + 8, th + 2);
    {
        double bx = W - bw - 0.5, by = 0.5, bh = th + 2, r = bh / 2;
        cairo_new_path(cr);
        cairo_arc(cr, bx + r, by + r, r, G_PI / 2, 3 * G_PI / 2);
        cairo_arc(cr, bx + bw - r, by + r, r, -G_PI / 2, G_PI / 2);
        cairo_close_path(cr);
        cairo_set_source_rgb(cr, 0.80, 0.13, 0.13);
        cairo_fill_preserve(cr);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
        cairo_move_to(cr, bx + (bw - tw) / 2.0, by + 1);
        pango_cairo_show_layout(cr, lay);
    }
    pango_font_description_free(fd);
    g_object_unref(lay);
    cairo_destroy(cr);
    pb = surface_to_pixbuf(cs);
    cairo_surface_destroy(cs);
    *hot_x = size / 2;
    *hot_y = 10 + off * (shown - 1) + size / 2;
    return pb;
}

/* Después del de la vista (que pone el dibujo de un solo archivo). */
static void
on_drag_begin_stack(GtkWidget *w, GdkDragContext *ctx, CrowTab *t)
{
    int        hx, hy;
    GdkPixbuf *pb = drag_stack_icon(t, &hx, &hy);

    if (pb) {
        gtk_drag_set_icon_pixbuf(ctx, pb, hx, hy);
        g_object_unref(pb);
    }
}

static gboolean
on_tree_release(GtkWidget *w, GdkEventButton *ev, CrowTab *t)
{
    GtkTreePath *p = NULL;

    if (ev->button != 1 || !t->click_path)
        return FALSE;
    if (!t->click_dragged &&
        gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y, &p, NULL, NULL, NULL) &&
        !gtk_tree_path_compare(p, t->click_path)) {
        GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(w));
        gtk_tree_selection_unselect_all(sel);
        gtk_tree_selection_select_path(sel, p);
        gtk_tree_view_set_cursor(GTK_TREE_VIEW(w), p, NULL, FALSE);
        gtk_tree_path_free(t->click_path);
        t->click_path = NULL;
        gtk_tree_path_free(p);
        tab_activate_selection(t, FALSE);
        return FALSE;
    }
    gtk_tree_path_free(p);
    gtk_tree_path_free(t->click_path);
    t->click_path = NULL;
    return FALSE;
}

static void
on_tree_drag_begin(GtkWidget *w, GdkDragContext *ctx, CrowTab *t)
{
    t->click_dragged = TRUE;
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
    GtkWidget         *tv = gtk_tree_view_new_with_model(t->detached ? NULL : t->filter);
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
        g_object_set(r, "xalign", cols[i].xalign,
                     "ypad", prefs.density == 0 ? 0 : prefs.density == 1 ? 1 : 4, NULL);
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
    if (t->find) {   /* búsqueda: en qué carpeta está cada resultado */
        c = gtk_tree_view_column_new();
        gtk_tree_view_column_set_title(c, _("Folder"));
        r = gtk_cell_renderer_text_new();
        g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_MIDDLE,
                     "ypad", prefs.density == 0 ? 0 : prefs.density == 1 ? 1 : 4, NULL);
        gtk_tree_view_column_pack_start(c, r, TRUE);
        gtk_tree_view_column_add_attribute(c, r, "text", COL_FOLDER);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
        gtk_tree_view_column_set_fixed_width(c, 260);
        gtk_tree_view_insert_column(GTK_TREE_VIEW(tv), c, 1);
    }
    /* filas de alto fijo: mucho más rápido con miles de archivos */
    gtk_tree_view_set_fixed_height_mode(GTK_TREE_VIEW(tv), TRUE);

    g_signal_connect(tv, "row-activated", G_CALLBACK(on_row_activated), t);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), "changed",
                     G_CALLBACK(on_selection_changed), t);
    g_signal_connect(tv, "button-press-event", G_CALLBACK(on_button_press), t);
    g_signal_connect(tv, "button-release-event", G_CALLBACK(on_tree_release), t);
    g_signal_connect(tv, "drag-begin", G_CALLBACK(on_tree_drag_begin), t);
    g_signal_connect_after(tv, "drag-begin", G_CALLBACK(on_drag_begin_stack), t);
    g_signal_connect(tv, "popup-menu", G_CALLBACK(on_popup_menu), t);
    tab_setup_dnd(t, tv);
    return tv;
}

/* El nombre completo, solo si en la vista quedó cortado con «…» */
static gboolean
on_icon_tooltip(GtkWidget *w, int x, int y, gboolean kbd, GtkTooltip *tip, CrowTab *t)
{
    GtkTreePath *p;
    GtkTreeIter  it;
    GtkCellRenderer *text = g_object_get_data(G_OBJECT(w), "crow-text");
    char        *name = NULL;
    gboolean     show = FALSE;

    if (kbd || !(p = exo_icon_view_get_path_at_pos(EXO_ICON_VIEW(w), x, y)))
        return FALSE;
    if (gtk_tree_model_get_iter(t->filter, &it, p))
        gtk_tree_model_get(t->filter, &it, COL_NAME, &name, -1);
    if (name && text && crow_cell_text_is_cut(text, w, name)) {
        gtk_tooltip_set_text(tip, name);
        show = TRUE;
    }
    g_free(name);
    gtk_tree_path_free(p);
    return show;
}

static GtkWidget *
make_iconview(CrowTab *t, gboolean compact)
{
    GtkWidget       *iv = exo_icon_view_new();
    GtkCellRenderer *pr = gtk_cell_renderer_pixbuf_new();
    GtkCellRenderer *tr = crow_cell_text_new();

    if (!t->detached)
        exo_icon_view_set_model(EXO_ICON_VIEW(iv), t->filter);
    exo_icon_view_set_selection_mode(EXO_ICON_VIEW(iv), GTK_SELECTION_MULTIPLE);
    /* al cambiar el ancho, el espacio sobrante se reparte entre las
     * columnas en vez de quedar a la derecha */
    exo_icon_view_set_justify_columns(EXO_ICON_VIEW(iv), !compact);
    if (compact) {
        /* compacta: ícono chico y el nombre al lado, en columnas que se
         * leen de arriba abajo (como la vista compacta de PCManFM) */
        exo_icon_view_set_layout_mode(EXO_ICON_VIEW(iv), EXO_ICON_VIEW_LAYOUT_COLS);
        exo_icon_view_set_orientation(EXO_ICON_VIEW(iv), GTK_ORIENTATION_HORIZONTAL);
    } else {
        exo_icon_view_set_orientation(EXO_ICON_VIEW(iv), GTK_ORIENTATION_VERTICAL);
    }
    g_object_set(pr, "follow-state", TRUE, NULL);
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(iv), pr, FALSE);
    gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(iv), pr, "pixbuf", COL_ICON);
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(iv), tr, FALSE);
    gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(iv), tr, "text", COL_NAME);
    g_object_set_data(G_OBJECT(iv), "crow-pix", pr);   /* ExoIconView no tiene get_cells */
    g_object_set_data(G_OBJECT(iv), "crow-text", tr);
    /* escribir un nombre salta a él (como en PCManFM) */
    exo_icon_view_set_search_column(EXO_ICON_VIEW(iv), COL_NAME);
    gtk_widget_set_has_tooltip(iv, TRUE);
    g_signal_connect(iv, "query-tooltip", G_CALLBACK(on_icon_tooltip), t);

    g_signal_connect(iv, "item-activated", G_CALLBACK(on_item_activated), t);
    g_signal_connect(iv, "selection-changed", G_CALLBACK(on_selection_changed), t);
    g_signal_connect(iv, "button-press-event", G_CALLBACK(on_button_press), t);
    g_signal_connect(iv, "popup-menu", G_CALLBACK(on_popup_menu), t);
    g_signal_connect_after(iv, "drag-begin", G_CALLBACK(on_drag_begin_stack), t);
    exo_icon_view_set_single_click(EXO_ICON_VIEW(iv), prefs.single_click);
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
    /* íconos: los elementos se reacomodan al ancho, sin barra horizontal.
     * Compacta: columnas de arriba abajo, con barra horizontal (sin ella,
     * la ventana pediría el ancho de todas las columnas). */
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(t->scroll),
                                   mode == VIEW_ICONS ? GTK_POLICY_NEVER : GTK_POLICY_AUTOMATIC,
                                   mode == VIEW_COMPACT ? GTK_POLICY_NEVER : GTK_POLICY_AUTOMATIC);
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
        char *name = t->find ? g_file_get_relative_path(t->dir, sel->data)
                             : g_file_get_basename(sel->data);
        select_name(t, name);
        g_free(name);
        g_list_free_full(sel, g_object_unref);
    }
    if (had_focus)
        tab_focus(t);
}

/* ---- crear y destruir ----------------------------------------------- */

static CrowTab *tab_new_full(CrowWindow *w, GFile *dir, CrowFind *find);

CrowTab *
tab_new(CrowWindow *w, GFile *dir)
{
    return tab_new_full(w, dir, NULL);
}

/* Pestaña de resultados: vista detallada, con la columna Carpeta. */
CrowTab *
tab_new_search(CrowWindow *w, CrowFind *find)
{
    return tab_new_full(w, find->root, find);
}

static CrowTab *
tab_new_full(CrowWindow *w, GFile *dir, CrowFind *find)
{
    CrowTab   *t = g_new0(CrowTab, 1);
    GtkWidget *content;

    t->win = w;
    t->store = new_store();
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
    if (find) {
        t->find = find;
        t->dir = g_object_ref(find->root);
        tab_set_view(t, VIEW_DETAILS);
        load(t);
    } else {
        tab_set_view(t, prefs.view);
        tab_go(t, dir, FALSE);
    }
    return t;
}

/* Otra búsqueda en la misma pestaña (Ctrl+Mayús+F desde una búsqueda). */
void
tab_set_search(CrowTab *t, CrowFind *find)
{
    if (t->find)
        find_free(t->find);
    t->find = find;
    if (!g_file_equal(t->dir, find->root)) {
        t->back = g_list_prepend(t->back, g_object_ref(t->dir));
        g_object_unref(t->dir);
        t->dir = g_object_ref(find->root);
    }
    if (t->filter_raw)
        tab_set_filter(t, NULL);
    t->mode = N_VIEWS;   /* rehacer la detallada: la columna Carpeta */
    tab_set_view(t, VIEW_DETAILS);
    load(t);
}

/* Llegan resultados de find.c (en el hilo principal). infos: GFileInfo
 * con el nombre cambiado por la ruta relativa. */
void
tab_find_results(CrowTab *t, GList *infos, const char *status, gboolean done)
{
    GList *l;
    for (l = infos; l; l = l->next)
        upsert(t, l->data);
    g_free(t->find_status);
    t->find_status = g_strdup(status);
    if (done)
        finish_loading(t);
    else
        crow_window_update_status(t->win);
}

/* Esc: detener la búsqueda; queda lo encontrado hasta ahí. */
void
tab_find_stop(CrowTab *t)
{
    if (!t->find || !t->loading)
        return;
    stop_listing(t);
    g_free(t->find_status);
    t->find_status = g_strdup(_("stopped"));
    finish_loading(t);
}

/* Después de borrar, mover o mandar a la papelera: los resultados que ya
 * no existen se van de la lista (una búsqueda no tiene monitor). */
void
tab_find_prune(CrowTab *t)
{
    GHashTableIter hi;
    gpointer       key, val;
    GPtrArray     *gone;
    guint          i;

    if (!t->find)
        return;
    gone = g_ptr_array_new_with_free_func(g_free);
    g_hash_table_iter_init(&hi, t->rows);
    while (g_hash_table_iter_next(&hi, &key, &val)) {
        GFile *f = tab_file(t, key);
        if (!g_file_query_exists(f, NULL))
            g_ptr_array_add(gone, g_strdup(key));
        g_object_unref(f);
    }
    for (i = 0; i < gone->len; i++)
        remove_name(t, g_ptr_array_index(gone, i));
    g_ptr_array_free(gone, TRUE);
    crow_window_update_status(t->win);
}

/* Renombrado desde la búsqueda: la fila vieja se va y entra la nueva. */
void
tab_find_renamed(CrowTab *t, GFile *old, GFile *now)
{
    char      *rel_old = g_file_get_relative_path(t->dir, old);
    char      *rel_new = g_file_get_relative_path(t->dir, now);
    GFileInfo *info;

    if (rel_old)
        remove_name(t, rel_old);
    info = rel_new ? g_file_query_info(now, LIST_ATTRS, G_FILE_QUERY_INFO_NONE, NULL, NULL) : NULL;
    if (info) {
        g_file_info_set_name(info, rel_new);
        upsert(t, info);
        select_name(t, rel_new);
        g_object_unref(info);
    }
    g_free(rel_old);
    g_free(rel_new);
    crow_window_update_status(t->win);
}

void
tab_free(CrowTab *t)
{
    if (t->thumb_idle)
        g_source_remove(t->thumb_idle);
    if (t->attach_id)
        g_source_remove(t->attach_id);
    if (t->find)
        find_free(t->find);
    if (t->click_path)
        gtk_tree_path_free(t->click_path);
    g_free(t->find_status);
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
