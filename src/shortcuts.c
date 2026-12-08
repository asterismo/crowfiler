/* shortcuts.c - Ayuda → Atajos de teclado (F1)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * La lista se arma recorriendo los menús de la ventana: así nunca queda
 * desactualizada. Al final van las teclas que no están en ningún menú
 * (las del panel lateral, la terminal y la búsqueda).
 */
#include <string.h>
#include "crowfiler.h"

enum { S_TEXT, S_KEYS, S_WEIGHT, S_BG, N_S };

static char *
strip_mnemonic(const char *s)
{
    GString *out = g_string_new(NULL);
    for (; s && *s; s++) {
        if (*s == '_' && s[1] != '_')
            continue;
        g_string_append_c(out, *s);
    }
    /* "Comprimir…" queda igual; "Ver" sin el guion bajo */
    return g_string_free(out, FALSE);
}

static GtkTreeIter
section(GtkTreeStore *st, const char *title)
{
    GtkTreeIter it;
    gtk_tree_store_insert_with_values(st, &it, NULL, -1, S_TEXT, title, S_KEYS, "",
                                      S_WEIGHT, PANGO_WEIGHT_BOLD, S_BG, TRUE, -1);
    return it;
}

static void
row(GtkTreeStore *st, GtkTreeIter *parent, const char *text, const char *keys)
{
    gtk_tree_store_insert_with_values(st, NULL, parent, -1, S_TEXT, text, S_KEYS, keys,
                                      S_WEIGHT, PANGO_WEIGHT_NORMAL, S_BG, FALSE, -1);
}

/* Agrega los elementos de un menú que tienen atajo (también los de sus
 * submenús, como Ver → Ordenar por). */
static int
add_menu(GtkTreeStore *st, GtkTreeIter *sec, GtkWidget *menu)
{
    GList *items = gtk_container_get_children(GTK_CONTAINER(menu)), *l;
    int    n = 0;

    for (l = items; l; l = l->next) {
        GtkWidget  *mi = l->data;
        GtkAction  *a;
        const char *path;
        GtkAccelKey key;

        if (!GTK_IS_MENU_ITEM(mi))
            continue;
        if (gtk_menu_item_get_submenu(GTK_MENU_ITEM(mi)))
            n += add_menu(st, sec, gtk_menu_item_get_submenu(GTK_MENU_ITEM(mi)));
        a = gtk_activatable_get_related_action(GTK_ACTIVATABLE(mi));
        if (!a || !gtk_action_get_visible(a))
            continue;
        path = gtk_action_get_accel_path(a);
        if (path && gtk_accel_map_lookup_entry(path, &key) && key.accel_key) {
            char *label = strip_mnemonic(gtk_action_get_label(a));
            char *keys = gtk_accelerator_get_label(key.accel_key, key.accel_mods);
            row(st, sec, label, keys);
            g_free(keys);
            g_free(label);
            n++;
        }
    }
    g_list_free(items);
    return n;
}

static void
fill(GtkTreeStore *st, CrowWindow *w)
{
    GList      *tops = gtk_container_get_children(GTK_CONTAINER(w->menubar)), *l;
    GtkTreeIter sec;

    for (l = tops; l; l = l->next) {
        GtkWidget *sub = gtk_menu_item_get_submenu(GTK_MENU_ITEM(l->data));
        char      *title;
        if (!sub)
            continue;
        title = strip_mnemonic(gtk_menu_item_get_label(GTK_MENU_ITEM(l->data)));
        sec = section(st, title);
        if (!add_menu(st, &sec, sub))
            gtk_tree_store_remove(st, &sec);
        g_free(title);
    }
    g_list_free(tops);

    sec = section(st, _("Other keys"));
    row(st, &sec, _("Open"), _("Enter, double click"));
    row(st, &sec, _("Go up one folder"), _("Backspace"));
    row(st, &sec, _("Next / previous tab"), _("Ctrl+Tab / Shift+Ctrl+Tab"));
    row(st, &sec, _("Go to tab 1…9"), _("Alt+1…9"));
    row(st, &sec, _("Right-click menu"), _("Menu, Shift+F10"));
    row(st, &sec, _("Back / forward (mouse)"), _("Buttons 8 and 9"));

    sec = section(st, _("In the side panel"));
    row(st, &sec, _("Eject the device"), _("Ctrl+E"));
    row(st, &sec, _("Rename the bookmark"), _("F2"));
    row(st, &sec, _("Remove the bookmark"), _("Delete"));
    row(st, &sec, _("Move the bookmark up / down"), _("Alt+Up / Alt+Down"));

    sec = section(st, _("In the terminal"));
    row(st, &sec, _("Hide the terminal"), _("F4"));
    row(st, &sec, _("Copy / paste"), _("Shift+Ctrl+C / Shift+Ctrl+V"));

    sec = section(st, _("In the filter and the search"));
    row(st, &sec, _("Remove the filter"), _("Esc"));
    row(st, &sec, _("Show the result in its folder"), _("Ctrl+Enter"));
    row(st, &sec, _("Stop the search / close"), _("Esc"));
}

static GtkWidget *open_win;

static gboolean
on_key(GtkWidget *win, GdkEventKey *ev, gpointer data)
{
    guint mods = ev->state & gtk_accelerator_get_default_mod_mask();
    if (ev->keyval == GDK_Escape || ev->keyval == GDK_F1 ||
        (mods == GDK_CONTROL_MASK && (ev->keyval == GDK_w || ev->keyval == GDK_W))) {
        gtk_widget_destroy(win);
        return TRUE;
    }
    return FALSE;
}

void
shortcuts_show(CrowWindow *w)
{
    GtkWidget         *win, *vbox, *scroll, *view, *bb, *close;
    GtkTreeStore      *st;
    GtkCellRenderer   *r;
    GtkTreeViewColumn *c;
    GdkColor           bg;
    char              *title;

    if (open_win) {
        gtk_window_present(GTK_WINDOW(open_win));
        return;
    }
    win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    open_win = win;
    g_signal_connect(win, "destroy", G_CALLBACK(gtk_widget_destroyed), &open_win);
    title = g_strdup_printf("%s — %s", _("Keyboard Shortcuts"), CROW_NAME);
    gtk_window_set_title(GTK_WINDOW(win), title);
    g_free(title);
    gtk_window_set_icon_name(GTK_WINDOW(win), "crowfiler");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(w->win));
    gtk_window_set_default_size(GTK_WINDOW(win), 500, 560);
    gtk_container_set_border_width(GTK_CONTAINER(win), 8);

    st = gtk_tree_store_new(N_S, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_BOOLEAN);
    fill(st, w);
    view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(st));
    g_object_unref(st);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(view), FALSE);
    gtk_tree_view_set_show_expanders(GTK_TREE_VIEW(view), FALSE);
    gtk_tree_view_set_level_indentation(GTK_TREE_VIEW(view), 14);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(view), TRUE);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(view), S_TEXT);
    bg = gtk_widget_get_style(win)->bg[GTK_STATE_NORMAL];

    r = gtk_cell_renderer_text_new();
    g_object_set(r, "cell-background-gdk", &bg, NULL);
    c = gtk_tree_view_column_new_with_attributes(NULL, r, "text", S_TEXT, "weight", S_WEIGHT,
                                                 "cell-background-set", S_BG, NULL);
    gtk_tree_view_column_set_expand(c, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(view), c);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "cell-background-gdk", &bg, "foreground", "#3465a4", NULL);
    c = gtk_tree_view_column_new_with_attributes(NULL, r, "text", S_KEYS,
                                                 "cell-background-set", S_BG, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(view), c);
    gtk_tree_view_expand_all(GTK_TREE_VIEW(view));

    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), view);

    bb = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_END);
    close = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_destroy), win);
    gtk_container_add(GTK_CONTAINER(bb), close);

    vbox = gtk_vbox_new(FALSE, 8);
    gtk_box_pack_start(GTK_BOX(vbox), scroll, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), bb, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(win), vbox);
    g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), NULL);
    gtk_widget_show_all(win);
    gtk_widget_grab_focus(close);
}
