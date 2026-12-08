/* places.c - panel lateral: lugares y marcadores
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Los marcadores son los mismos de GTK (~/.config/gtk-3.0/bookmarks y
 * ~/.gtk-bookmarks), así se comparten con Thunar, PCManFM y los diálogos
 * de abrir y guardar. Los dispositivos USB llegan en la etapa 5.
 */
#include <string.h>
#include "crowfiler.h"

enum { P_ICON, P_NAME, P_URI, P_SEP, P_HEADER, P_N };

static GtkListStore *
store_of(CrowWindow *w)
{
    return g_object_get_data(G_OBJECT(w->sidebar), "places-store");
}

static GtkTreeView *
view_of(CrowWindow *w)
{
    return g_object_get_data(G_OBJECT(w->sidebar), "places-view");
}

static void
add_row(GtkListStore *s, const char *icon, const char *name, const char *uri)
{
    GtkTreeIter it;
    gtk_list_store_insert_with_values(s, &it, -1, P_ICON, icon, P_NAME, name,
                                      P_URI, uri, P_SEP, FALSE, P_HEADER, FALSE, -1);
}

static void
add_header(GtkListStore *s, const char *title)
{
    GtkTreeIter it;
    char       *m = g_markup_printf_escaped("<b>%s</b>", title);
    gtk_list_store_insert_with_values(s, &it, -1, P_NAME, m, P_SEP, FALSE, P_HEADER, TRUE, -1);
    g_free(m);
}

static void
add_path(GtkListStore *s, const char *icon, const char *name, const char *path)
{
    char *uri = g_filename_to_uri(path, NULL, NULL);
    char *esc = g_markup_escape_text(name, -1);
    if (uri)
        add_row(s, icon, esc, uri);
    g_free(esc);
    g_free(uri);
}

static void
add_special(GtkListStore *s, GUserDirectory d, const char *icon, GHashTable *seen)
{
    const char *p = g_get_user_special_dir(d);
    char       *base;

    /* XDG apunta las que no existen a la carpeta personal */
    if (!p || g_str_equal(p, g_get_home_dir()) || !g_file_test(p, G_FILE_TEST_IS_DIR) ||
        g_hash_table_contains(seen, p))
        return;
    g_hash_table_add(seen, g_strdup(p));
    base = g_filename_display_basename(p);
    add_path(s, icon, base, p);
    g_free(base);
}

static void
load_bookmarks(GtkListStore *s, const char *file, GHashTable *seen, gboolean *header)
{
    char  *data = NULL;
    char **lines;
    int    i;

    if (!g_file_get_contents(file, &data, NULL, NULL))
        return;
    lines = g_strsplit(data, "\n", -1);
    for (i = 0; lines[i]; i++) {
        char  *line = g_strstrip(lines[i]);
        char  *sp, *label = NULL, *name, *esc;
        GFile *f;

        if (!*line)
            continue;
        sp = strchr(line, ' ');
        if (sp) {
            *sp = '\0';
            label = sp + 1;
        }
        if (g_hash_table_contains(seen, line))
            continue;
        g_hash_table_add(seen, g_strdup(line));
        f = g_file_new_for_uri(line);
        if (label && *label) {
            name = g_strdup(label);
        } else {
            char *b = g_file_get_basename(f);
            name = b ? g_filename_display_name(b) : g_strdup(line);
            g_free(b);
        }
        if (!*header) {
            GtkTreeIter it;
            gtk_list_store_insert_with_values(s, &it, -1, P_SEP, TRUE, -1);
            add_header(s, _("Bookmarks"));
            *header = TRUE;
        }
        esc = g_markup_escape_text(name, -1);
        add_row(s, g_file_is_native(f) ? "folder" : "folder-remote", esc, line);
        g_free(esc);
        g_free(name);
        g_object_unref(f);
    }
    g_strfreev(lines);
    g_free(data);
}

void
places_refresh(CrowWindow *w)
{
    GtkListStore *s = store_of(w);
    GHashTable   *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    const char *const *schemes = g_vfs_get_supported_uri_schemes(g_vfs_get_default());
    gboolean      header = FALSE;
    char         *f;
    int           i;

    gtk_list_store_clear(s);
    add_header(s, _("Places"));
    add_path(s, "user-home", _("Home"), g_get_home_dir());
    g_hash_table_add(seen, g_strdup(g_get_home_dir()));
    add_special(s, G_USER_DIRECTORY_DESKTOP,   "user-desktop",     seen);
    add_special(s, G_USER_DIRECTORY_DOCUMENTS, "folder-documents", seen);
    add_special(s, G_USER_DIRECTORY_DOWNLOAD,  "folder-download",  seen);
    add_special(s, G_USER_DIRECTORY_PICTURES,  "folder-pictures",  seen);
    add_special(s, G_USER_DIRECTORY_MUSIC,     "folder-music",     seen);
    add_special(s, G_USER_DIRECTORY_VIDEOS,    "folder-videos",    seen);
    add_path(s, "drive-harddisk", _("File System"), "/");
    /* la papelera necesita gvfs */
    for (i = 0; schemes && schemes[i]; i++)
        if (g_str_equal(schemes[i], "trash")) {
            add_row(s, "user-trash", _("Trash"), "trash:///");
            break;
        }

    g_hash_table_remove_all(seen);
    f = g_build_filename(g_get_user_config_dir(), "gtk-3.0", "bookmarks", NULL);
    load_bookmarks(s, f, seen, &header);
    g_free(f);
    f = g_build_filename(g_get_home_dir(), ".gtk-bookmarks", NULL);
    load_bookmarks(s, f, seen, &header);
    g_free(f);
    g_hash_table_destroy(seen);
}

void
places_select_current(CrowWindow *w)
{
    CrowTab          *t = crow_window_current_tab(w);
    GtkTreeModel     *m = GTK_TREE_MODEL(store_of(w));
    GtkTreeSelection *sel = gtk_tree_view_get_selection(view_of(w));
    GtkTreeIter       it;
    char             *cur;
    gboolean          found = FALSE;

    if (!t)
        return;
    cur = g_file_get_uri(t->dir);
    if (gtk_tree_model_get_iter_first(m, &it)) {
        do {
            char *uri;
            gtk_tree_model_get(m, &it, P_URI, &uri, -1);
            if (uri && g_str_equal(uri, cur)) {
                gtk_tree_selection_select_iter(sel, &it);
                found = TRUE;
            }
            g_free(uri);
        } while (!found && gtk_tree_model_iter_next(m, &it));
    }
    if (!found)
        gtk_tree_selection_unselect_all(sel);
    g_free(cur);
}

static void
go_row(CrowWindow *w, GtkTreePath *p, gboolean new_tab)
{
    GtkTreeModel *m = GTK_TREE_MODEL(store_of(w));
    GtkTreeIter   it;
    char         *uri = NULL;

    if (!gtk_tree_model_get_iter(m, &it, p))
        return;
    gtk_tree_model_get(m, &it, P_URI, &uri, -1);
    if (uri) {
        GFile *f = g_file_new_for_uri(uri);
        crow_window_go(w, f, new_tab);
        g_object_unref(f);
        g_free(uri);
    }
}

/* un clic alcanza (como en GNOME 2); el del medio abre otra pestaña */
static gboolean
on_press(GtkWidget *tv, GdkEventButton *ev, CrowWindow *w)
{
    GtkTreePath *p;

    if (ev->type != GDK_BUTTON_PRESS || (ev->button != 1 && ev->button != 2))
        return FALSE;
    if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(tv), (int)ev->x, (int)ev->y,
                                       &p, NULL, NULL, NULL))
        return FALSE;
    go_row(w, p, ev->button == 2);
    gtk_tree_path_free(p);
    return ev->button == 2;
}

static void
on_activated(GtkTreeView *tv, GtkTreePath *p, GtkTreeViewColumn *c, CrowWindow *w)
{
    go_row(w, p, FALSE);
}

static gboolean
is_separator(GtkTreeModel *m, GtkTreeIter *it, gpointer data)
{
    gboolean sep;
    gtk_tree_model_get(m, it, P_SEP, &sep, -1);
    return sep;
}

static gboolean
can_select(GtkTreeSelection *s, GtkTreeModel *m, GtkTreePath *p, gboolean cur, gpointer d)
{
    GtkTreeIter it;
    gboolean    header, sep;
    gtk_tree_model_get_iter(m, &it, p);
    gtk_tree_model_get(m, &it, P_HEADER, &header, P_SEP, &sep, -1);
    return !header && !sep;
}

static void
icon_visible(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer d)
{
    gboolean header;
    gtk_tree_model_get(m, it, P_HEADER, &header, -1);
    g_object_set(r, "visible", !header, NULL);
}

GtkWidget *
places_new(CrowWindow *w)
{
    GtkListStore      *s = gtk_list_store_new(P_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                              G_TYPE_BOOLEAN, G_TYPE_BOOLEAN);
    GtkWidget         *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(s));
    GtkWidget         *sw = gtk_scrolled_window_new(NULL, NULL);
    GtkTreeViewColumn *c = gtk_tree_view_column_new();
    GtkCellRenderer   *r;

    r = gtk_cell_renderer_pixbuf_new();
    g_object_set(r, "stock-size", GTK_ICON_SIZE_MENU, "xpad", 2, NULL);
    gtk_tree_view_column_pack_start(c, r, FALSE);
    gtk_tree_view_column_add_attribute(c, r, "icon-name", P_ICON);
    gtk_tree_view_column_set_cell_data_func(c, r, icon_visible, NULL, NULL);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, "ypad", 1, NULL);
    gtk_tree_view_column_pack_start(c, r, TRUE);
    gtk_tree_view_column_add_attribute(c, r, "markup", P_NAME);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);

    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tv), FALSE);
    gtk_tree_view_set_row_separator_func(GTK_TREE_VIEW(tv), is_separator, NULL, NULL);
    gtk_tree_selection_set_select_function(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)),
                                           can_select, NULL, NULL);
    g_signal_connect(tv, "button-press-event", G_CALLBACK(on_press), w);
    g_signal_connect(tv, "row-activated", G_CALLBACK(on_activated), w);

    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), tv);

    g_object_set_data_full(G_OBJECT(sw), "places-store", s, g_object_unref);
    g_object_set_data(G_OBJECT(sw), "places-view", tv);
    w->sidebar = sw;
    places_refresh(w);
    return sw;
}
