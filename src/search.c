/* search.c - buscar por nombre en una carpeta y sus subcarpetas
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Una ventana aparte, que se puede dejar abierta mientras se trabaja. La
 * búsqueda corre en un hilo; los resultados llegan de a tandas. No
 * importan las mayúsculas ni las tildes ("arbol" encuentra "Árbol"), y
 * con * y ? se pueden usar comodines ("*.pdf", "foto??.jpg").
 */
#include <string.h>
#include "crowfiler.h"

#define MAX_RESULTS 5000

enum { R_ICON, R_NAME, R_FOLDER, R_SIZE, R_MTIME, R_FILE, R_IS_DIR, R_SIZE_N, R_MTIME_N, N_R };

typedef struct {
    int           ref;
    GCancellable *cancel;
    GFile        *root;
    char         *key;          /* doblado: minúsculas, sin tildes */
    gboolean      glob, hidden;
    GMutex        lock;
    GList        *found;        /* GFileInfo* con "crow::file" (GFile) */
    guint         n_dirs, n_found;
    char         *current;      /* carpeta que se está mirando */
    gboolean      done;
} Search;

typedef struct {
    GtkWidget    *win, *entry, *hidden, *go, *view, *status, *show_btn;
    GtkListStore *store;
    GtkWindow    *parent;       /* la ventana de CrowFiler (puede cerrarse antes) */
    GFile        *root;
    Search       *s;
    guint         timer;
    guint         shown;
} SearchWin;

static void
search_unref(Search *s)
{
    if (!g_atomic_int_dec_and_test(&s->ref))   /* la ventana y el hilo tienen uno cada uno */
        return;
    g_object_unref(s->cancel);
    g_object_unref(s->root);
    g_list_free_full(s->found, g_object_unref);
    g_free(s->key);
    g_free(s->current);
    g_mutex_clear(&s->lock);
    g_free(s);
}

static char *
fold(const char *str)
{
    char    *n = g_utf8_normalize(str, -1, G_NORMALIZE_NFD);
    char    *low = g_utf8_casefold(n ? n : str, -1);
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
skip_dir(GFile *f)
{
    static const char *skip[] = { "/proc", "/sys", "/dev", "/run" };
    char    *p = g_file_get_path(f);
    gboolean res = FALSE;
    guint    i;
    for (i = 0; p && i < G_N_ELEMENTS(skip); i++)
        if (!strcmp(p, skip[i]))
            res = TRUE;
    g_free(p);
    return res;
}

/* ---- el hilo ------------------------------------------------------------ */

static gpointer
search_thread(gpointer data)
{
    Search *s = data;
    GQueue  dirs = G_QUEUE_INIT;
    GFile  *d;

    g_queue_push_tail(&dirs, g_object_ref(s->root));
    while ((d = g_queue_pop_head(&dirs))) {
        GFileEnumerator *en;
        GFileInfo       *i;

        if (g_cancellable_is_cancelled(s->cancel)) {
            g_object_unref(d);
            continue;   /* vaciar la cola */
        }
        g_mutex_lock(&s->lock);
        g_free(s->current);
        s->current = g_file_get_parse_name(d);
        s->n_dirs++;
        g_mutex_unlock(&s->lock);

        en = g_file_enumerate_children(d, "standard::name,standard::display-name,standard::type,"
                                       "standard::size,standard::icon,standard::is-hidden,"
                                       "standard::is-backup,time::modified",
                                       G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, s->cancel, NULL);
        while (en && (i = g_file_enumerator_next_file(en, s->cancel, NULL))) {
            const char *dn = g_file_info_get_display_name(i);
            GFile      *c = g_file_get_child(d, g_file_info_get_name(i));
            gboolean    hid = g_file_info_get_is_hidden(i) || g_file_info_get_is_backup(i);
            char       *f;
            gboolean    match;

            if (hid && !s->hidden) {
                g_object_unref(c);
                g_object_unref(i);
                continue;
            }
            f = fold(dn);
            match = s->glob ? g_pattern_match_simple(s->key, f) : strstr(f, s->key) != NULL;
            g_free(f);
            if (g_file_info_get_file_type(i) == G_FILE_TYPE_DIRECTORY && !skip_dir(c))
                g_queue_push_tail(&dirs, g_object_ref(c));
            if (match) {
                g_mutex_lock(&s->lock);
                if (s->n_found < MAX_RESULTS) {
                    g_object_set_data_full(G_OBJECT(i), "crow-file", g_object_ref(c), g_object_unref);
                    s->found = g_list_prepend(s->found, g_object_ref(i));
                }
                s->n_found++;
                g_mutex_unlock(&s->lock);
            }
            g_object_unref(c);
            g_object_unref(i);
        }
        if (en)
            g_object_unref(en);
        g_object_unref(d);
    }
    g_mutex_lock(&s->lock);
    s->done = TRUE;
    g_mutex_unlock(&s->lock);
    search_unref(s);
    return NULL;
}

/* ---- hilo principal ------------------------------------------------------- */

static void
set_running(SearchWin *sw, gboolean running)
{
    gtk_button_set_label(GTK_BUTTON(sw->go), running ? _("_Stop") : _("_Search"));
    gtk_button_set_use_underline(GTK_BUTTON(sw->go), TRUE);
    gtk_button_set_image(GTK_BUTTON(sw->go), gtk_image_new_from_stock(
        running ? GTK_STOCK_STOP : GTK_STOCK_FIND, GTK_ICON_SIZE_BUTTON));
}

static char *
rel_folder(GFile *root, GFile *f)
{
    GFile *p = g_file_get_parent(f);
    char  *rel = p ? g_file_get_relative_path(root, p) : NULL;
    char  *res;
    if (p && g_file_equal(p, root))
        res = g_strdup(".");
    else if (rel)
        res = g_filename_display_name(rel);
    else
        res = p ? display_path(p) : g_strdup("");
    g_free(rel);
    if (p)
        g_object_unref(p);
    return res;
}

static gboolean
drain(gpointer data)
{
    SearchWin *sw = data;
    Search    *s = sw->s;
    GList     *got, *l;
    guint      dirs, found;
    gboolean   done;
    char      *cur, *msg;

    if (!s)
        return FALSE;
    g_mutex_lock(&s->lock);
    got = g_list_reverse(s->found);
    s->found = NULL;
    dirs = s->n_dirs;
    found = s->n_found;
    done = s->done;
    cur = g_strdup(s->current ? s->current : "");
    g_mutex_unlock(&s->lock);

    for (l = got; l; l = l->next) {
        GFileInfo  *i = l->data;
        GFile      *f = g_object_get_data(G_OBJECT(i), "crow-file");
        gboolean    is_dir = g_file_info_get_file_type(i) == G_FILE_TYPE_DIRECTORY;
        GdkPixbuf  *pix = icon_for_gicon(g_file_info_get_icon(i), 16, is_dir);
        char       *folder = rel_folder(sw->root, f);
        goffset     size = g_file_info_get_size(i);
        guint64     mt = g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_TIME_MODIFIED);
        char       *sz = is_dir ? g_strdup("") : format_size(size);
        char       *tm = format_time((gint64)mt);
        GtkTreeIter it;

        gtk_list_store_insert_with_values(sw->store, &it, -1,
            R_ICON, pix, R_NAME, g_file_info_get_display_name(i), R_FOLDER, folder,
            R_SIZE, sz, R_MTIME, tm, R_FILE, f, R_IS_DIR, is_dir,
            R_SIZE_N, (gint64)size, R_MTIME_N, (gint64)mt, -1);
        if (pix)
            g_object_unref(pix);
        g_free(folder);
        g_free(sz);
        g_free(tm);
        sw->shown++;
    }
    g_list_free_full(got, g_object_unref);

    if (done) {
        if (found == 0)
            msg = g_strdup(_("Nothing found."));
        else if (found > MAX_RESULTS)
            msg = g_strdup_printf(_("%u found; showing the first %u. Try a longer name."),
                                  found, MAX_RESULTS);
        else
            msg = g_strdup_printf(ngettext("%u found in %u folders", "%u found in %u folders", found),
                                  found, dirs);
    } else {
        msg = g_strdup_printf(ngettext("Searching… %u found — %s", "Searching… %u found — %s", found),
                              found, cur);
    }
    gtk_label_set_text(GTK_LABEL(sw->status), msg);
    g_free(msg);
    g_free(cur);
    if (done) {
        sw->timer = 0;
        sw->s = NULL;
        search_unref(s);
        set_running(sw, FALSE);
        return FALSE;
    }
    return TRUE;
}

static void
stop(SearchWin *sw)
{
    if (sw->s)
        g_cancellable_cancel(sw->s->cancel);   /* drain termina cuando el hilo avisa */
}

static void
start(SearchWin *sw)
{
    const char *text = gtk_entry_get_text(GTK_ENTRY(sw->entry));
    Search     *s;
    char       *t;

    if (sw->s) {
        stop(sw);
        return;
    }
    t = g_strstrip(g_strdup(text));
    if (!*t) {
        g_free(t);
        gtk_widget_grab_focus(sw->entry);
        return;
    }
    gtk_list_store_clear(sw->store);
    sw->shown = 0;
    s = g_new0(Search, 1);
    s->ref = 2;   /* este lado y el hilo */
    s->cancel = g_cancellable_new();
    s->root = g_object_ref(sw->root);
    s->key = fold(t);
    s->glob = strchr(t, '*') || strchr(t, '?');
    s->hidden = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sw->hidden));
    g_mutex_init(&s->lock);
    g_free(t);
    sw->s = s;
    set_running(sw, TRUE);
    gtk_label_set_text(GTK_LABEL(sw->status), _("Searching…"));
    g_thread_unref(g_thread_new("crowfiler-search", search_thread, s));
    sw->timer = g_timeout_add(150, drain, sw);
}

static void on_go(GtkButton *b, SearchWin *sw) { start(sw); }
static void on_entry_activate(GtkEntry *e, SearchWin *sw) { if (!sw->s) start(sw); }

static GFile *
selected_file(SearchWin *sw, gboolean *is_dir)
{
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(sw->view));
    GtkTreeModel     *m;
    GtkTreeIter       it;
    GFile            *f = NULL;
    if (!gtk_tree_selection_get_selected(sel, &m, &it))
        return NULL;
    gtk_tree_model_get(m, &it, R_FILE, &f, R_IS_DIR, is_dir, -1);
    return f;
}

static CrowWindow *
main_window(SearchWin *sw)
{
    CrowWindow *w = sw->parent ? g_object_get_data(G_OBJECT(sw->parent), "crow-window") : NULL;
    if (!w) {
        w = crow_window_new();
        gtk_widget_show(w->win);
    }
    return w;
}

/* Mostrar en la carpeta: la ventana de CrowFiler va ahí y lo marca. */
static void
show_in_folder(SearchWin *sw)
{
    gboolean    is_dir = FALSE;
    GFile      *f = selected_file(sw, &is_dir), *p;
    CrowWindow *w;
    CrowTab    *t;
    char       *name;

    if (!f)
        return;
    p = g_file_get_parent(f);
    w = main_window(sw);
    crow_window_go(w, p, FALSE);
    t = crow_window_current_tab(w);
    name = g_file_get_basename(f);
    if (t)
        tab_select_when_ready(t, name);
    gtk_window_present(GTK_WINDOW(w->win));
    g_free(name);
    g_object_unref(p);
    g_object_unref(f);
}

static void on_show_clicked(GtkButton *b, SearchWin *sw) { show_in_folder(sw); }

static void
on_row_activated(GtkTreeView *v, GtkTreePath *path, GtkTreeViewColumn *c, SearchWin *sw)
{
    gboolean is_dir = FALSE;
    GFile   *f = selected_file(sw, &is_dir);
    if (!f)
        return;
    if (is_dir) {
        CrowWindow *w = main_window(sw);
        crow_window_go(w, f, FALSE);
        gtk_window_present(GTK_WINDOW(w->win));
    } else {
        GFileInfo *i = g_file_query_info(f, "standard::*,access::*", G_FILE_QUERY_INFO_NONE, NULL, NULL);
        open_file(GTK_WINDOW(sw->win), f, i);
        if (i)
            g_object_unref(i);
    }
    g_object_unref(f);
}

static void
on_sel_changed(GtkTreeSelection *sel, SearchWin *sw)
{
    gtk_widget_set_sensitive(sw->show_btn, gtk_tree_selection_count_selected_rows(sel) > 0);
}

static gboolean
on_key(GtkWidget *win, GdkEventKey *ev, SearchWin *sw)
{
    guint mods = ev->state & gtk_accelerator_get_default_mod_mask();
    if (ev->keyval == GDK_Escape && sw->s) {   /* primero detiene; la segunda vez cierra */
        stop(sw);
        return TRUE;
    }
    if (ev->keyval == GDK_Escape || (mods == GDK_CONTROL_MASK && (ev->keyval == GDK_w || ev->keyval == GDK_W))) {
        gtk_widget_destroy(win);
        return TRUE;
    }
    if (mods == GDK_CONTROL_MASK && (ev->keyval == GDK_Return || ev->keyval == GDK_KP_Enter)) {
        show_in_folder(sw);
        return TRUE;
    }
    if (mods == GDK_CONTROL_MASK && (ev->keyval == GDK_f || ev->keyval == GDK_F || ev->keyval == GDK_l || ev->keyval == GDK_L)) {
        gtk_widget_grab_focus(sw->entry);
        return TRUE;
    }
    return FALSE;
}

static void
on_destroy(GtkWidget *win, SearchWin *sw)
{
    if (sw->timer)
        g_source_remove(sw->timer);
    if (sw->s) {
        /* el hilo puede seguir un ratito: termina solo y libera lo suyo */
        g_cancellable_cancel(sw->s->cancel);
        search_unref(sw->s);
    }
    if (sw->parent)
        g_object_remove_weak_pointer(G_OBJECT(sw->parent), (gpointer *)&sw->parent);
    g_object_unref(sw->root);
    g_free(sw);
}

static GtkTreeViewColumn *
text_col(GtkWidget *view, const char *title, int col, int sort, int width)
{
    GtkCellRenderer   *r = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(title, r, "text", col, NULL);
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    gtk_tree_view_column_set_resizable(c, TRUE);
    gtk_tree_view_column_set_sort_column_id(c, sort);
    if (width > 0) {
        gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
        gtk_tree_view_column_set_fixed_width(c, width);
    }
    gtk_tree_view_append_column(GTK_TREE_VIEW(view), c);
    return c;
}

void
search_show(CrowWindow *w, GFile *dir, const char *text)
{
    SearchWin *sw = g_new0(SearchWin, 1);
    GtkWidget *vbox, *hb, *lbl, *scroll, *bb, *close;
    GtkTreeViewColumn *c;
    GtkCellRenderer   *r;
    char      *where, *title;

    sw->root = g_object_ref(dir);
    sw->parent = GTK_WINDOW(w->win);
    g_object_add_weak_pointer(G_OBJECT(sw->parent), (gpointer *)&sw->parent);

    sw->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    where = display_path(dir);
    title = g_strdup_printf(_("Search in %s"), where);
    gtk_window_set_title(GTK_WINDOW(sw->win), title);
    gtk_window_set_icon_name(GTK_WINDOW(sw->win), "crowfiler");
    gtk_window_set_role(GTK_WINDOW(sw->win), "crowfiler-search");
    gtk_window_set_default_size(GTK_WINDOW(sw->win), 680, 440);
    gtk_container_set_border_width(GTK_CONTAINER(sw->win), 8);
    g_free(title);

    vbox = gtk_vbox_new(FALSE, 6);
    hb = gtk_hbox_new(FALSE, 6);
    lbl = gtk_label_new_with_mnemonic(_("_Name:"));
    sw->entry = gtk_entry_new();
    gtk_widget_set_tooltip_text(sw->entry,
        _("Part of the name. Case and accents don't matter; * and ? work as wildcards (*.pdf)."));
    gtk_entry_set_text(GTK_ENTRY(sw->entry), text ? text : "");
    gtk_label_set_mnemonic_widget(GTK_LABEL(lbl), sw->entry);
    sw->hidden = gtk_check_button_new_with_mnemonic(_("Include _hidden"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sw->hidden), prefs.show_hidden);
    sw->go = gtk_button_new();
    set_running(sw, FALSE);
    gtk_box_pack_start(GTK_BOX(hb), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), sw->entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hb), sw->hidden, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), sw->go, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hb, FALSE, FALSE, 0);

    sw->store = gtk_list_store_new(N_R, GDK_TYPE_PIXBUF, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                   G_TYPE_STRING, G_TYPE_FILE, G_TYPE_BOOLEAN, G_TYPE_INT64, G_TYPE_INT64);
    sw->view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(sw->store));
    g_object_unref(sw->store);
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(sw->view), TRUE);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(sw->view), R_NAME);
    c = gtk_tree_view_column_new();
    gtk_tree_view_column_set_title(c, _("Name"));
    r = gtk_cell_renderer_pixbuf_new();
    gtk_tree_view_column_pack_start(c, r, FALSE);
    gtk_tree_view_column_add_attribute(c, r, "pixbuf", R_ICON);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    gtk_tree_view_column_pack_start(c, r, TRUE);
    gtk_tree_view_column_add_attribute(c, r, "text", R_NAME);
    gtk_tree_view_column_set_resizable(c, TRUE);
    gtk_tree_view_column_set_sort_column_id(c, R_NAME);
    gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_fixed_width(c, 240);
    gtk_tree_view_append_column(GTK_TREE_VIEW(sw->view), c);
    text_col(sw->view, _("Folder"), R_FOLDER, R_FOLDER, 220);
    c = text_col(sw->view, _("Size"), R_SIZE, R_SIZE_N, 80);
    text_col(sw->view, _("Modified"), R_MTIME, R_MTIME_N, -1);
    (void)c;
    g_signal_connect(sw->view, "row-activated", G_CALLBACK(on_row_activated), sw);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(sw->view)), "changed",
                     G_CALLBACK(on_sel_changed), sw);
    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), sw->view);
    gtk_box_pack_start(GTK_BOX(vbox), scroll, TRUE, TRUE, 0);

    hb = gtk_hbox_new(FALSE, 6);
    sw->status = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(sw->status), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(sw->status), PANGO_ELLIPSIZE_MIDDLE);
    bb = gtk_hbutton_box_new();
    gtk_box_set_spacing(GTK_BOX(bb), 6);
    sw->show_btn = gtk_button_new_with_mnemonic(_("Show in _Folder"));
    gtk_button_set_image(GTK_BUTTON(sw->show_btn), gtk_image_new_from_stock(GTK_STOCK_DIRECTORY, GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_tooltip_text(sw->show_btn, _("Ctrl+Enter"));
    gtk_widget_set_sensitive(sw->show_btn, FALSE);
    g_signal_connect(sw->show_btn, "clicked", G_CALLBACK(on_show_clicked), sw);
    close = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_destroy), sw->win);
    gtk_container_add(GTK_CONTAINER(bb), sw->show_btn);
    gtk_container_add(GTK_CONTAINER(bb), close);
    gtk_box_pack_start(GTK_BOX(hb), sw->status, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hb), bb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hb, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(sw->win), vbox);

    g_signal_connect(sw->go, "clicked", G_CALLBACK(on_go), sw);
    g_signal_connect(sw->entry, "activate", G_CALLBACK(on_entry_activate), sw);
    g_signal_connect(sw->win, "key-press-event", G_CALLBACK(on_key), sw);
    g_signal_connect(sw->win, "destroy", G_CALLBACK(on_destroy), sw);
    gtk_widget_show_all(sw->win);
    gtk_widget_grab_focus(sw->entry);
    g_free(where);
    if (text && *text)
        start(sw);
}
