/* window.c - ventana principal: menú, barra de herramientas, pestañas,
 * panel lateral y barra de estado
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "crowfiler.h"
#include "tbstyle.h"

static int    n_windows;
static GList *windows;   /* CrowWindow* abiertas */

static void filter_sync(CrowWindow *w, CrowTab *t);
static void a_filter(GtkAction *a, CrowWindow *w);
static void a_search(GtkAction *a, CrowWindow *w);
static void a_open_container(GtkAction *a, CrowWindow *w);
static void a_shortcuts(GtkAction *a, CrowWindow *w);

static const int zoom_steps[] = { 24, 32, 48, 64, 96, 128, 192, 256 };

/* ---- pestañas ------------------------------------------------------- */

static CrowTab *
tab_of_page(GtkWidget *page)
{
    return page ? g_object_get_data(G_OBJECT(page), "crow-tab") : NULL;
}

CrowTab *
crow_window_current_tab(CrowWindow *w)
{
    int n = gtk_notebook_get_current_page(GTK_NOTEBOOK(w->notebook));
    return n < 0 ? NULL : tab_of_page(gtk_notebook_get_nth_page(GTK_NOTEBOOK(w->notebook), n));
}

void
crow_window_for_each_tab(CrowWindow *w, void (*fn)(CrowTab *))
{
    int i, n = gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->notebook));
    for (i = 0; i < n; i++)
        fn(tab_of_page(gtk_notebook_get_nth_page(GTK_NOTEBOOK(w->notebook), i)));
}

static void
update_tabs_visible(CrowWindow *w)
{
    /* con una sola pestaña no hace falta la fila de pestañas */
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(w->notebook),
                               gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->notebook)) > 1);
}

static void
on_tab_close_clicked(GtkButton *b, CrowTab *t)
{
    crow_window_close_tab(t->win, t);
}

/* clic del medio sobre la pestaña: la cierra */
static gboolean
on_tab_label_press(GtkWidget *ebox, GdkEventButton *ev, CrowTab *t)
{
    if (ev->type == GDK_BUTTON_PRESS && ev->button == 2) {
        crow_window_close_tab(t->win, t);
        return TRUE;
    }
    return FALSE;
}

static GtkWidget *
make_tab_label(CrowTab *t)
{
    GtkWidget *ebox = gtk_event_box_new();
    GtkWidget *close = gtk_button_new();
    GtkWidget *img = gtk_image_new_from_stock(GTK_STOCK_CLOSE, GTK_ICON_SIZE_MENU);
    GtkRcStyle *rc = gtk_rc_style_new();

    gtk_event_box_set_visible_window(GTK_EVENT_BOX(ebox), FALSE);
    gtk_button_set_relief(GTK_BUTTON(close), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(close), FALSE);
    gtk_container_add(GTK_CONTAINER(close), img);
    /* botón chiquito, como en GNOME 2 */
    rc->xthickness = rc->ythickness = 0;
    gtk_widget_modify_style(close, rc);
    g_object_unref(rc);
    gtk_widget_set_tooltip_text(close, _("Close tab"));
    g_signal_connect(close, "clicked", G_CALLBACK(on_tab_close_clicked), t);

    gtk_box_pack_start(GTK_BOX(t->label_box), close, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(ebox), t->label_box);
    g_signal_connect(ebox, "button-press-event", G_CALLBACK(on_tab_label_press), t);
    gtk_widget_show(t->label);
    gtk_widget_show_all(close);
    gtk_widget_show(t->label_box);
    gtk_widget_show(ebox);
    return ebox;
}

static CrowTab *insert_tab(CrowWindow *w, CrowTab *t, gboolean switch_to);

CrowTab *
crow_window_add_tab(CrowWindow *w, GFile *dir, gboolean switch_to)
{
    return insert_tab(w, tab_new(w, dir), switch_to);
}

/* Los resultados de una búsqueda: en la misma pestaña si ya es una
 * búsqueda (buscar de nuevo), si no en una pestaña nueva. Se queda con find. */
CrowTab *
crow_window_add_search(CrowWindow *w, CrowFind *find)
{
    CrowTab *t = crow_window_current_tab(w);

    if (t && t->find) {
        tab_set_search(t, find);
        crow_window_tab_changed(w, t);
        tab_focus(t);
        return t;
    }
    return insert_tab(w, tab_new_search(w, find), TRUE);
}

static void
prune_tab(CrowTab *t)
{
    tab_find_prune(t);
}

/* Se borró, movió o mandó a la papelera algo: las búsquedas no tienen
 * monitor, así que se fijan qué resultados ya no están. */
void
crow_windows_files_changed(void)
{
    GList *l;
    for (l = windows; l; l = l->next)
        crow_window_for_each_tab(l->data, prune_tab);
}

/* Cambiaron los colores o la letra de la terminal: a todas las ventanas. */
void
crow_windows_terminal_changed(void)
{
    GList *l;
    for (l = windows; l; l = l->next)
        term_apply(l->data);
}

static CrowTab *
insert_tab(CrowWindow *w, CrowTab *t, gboolean switch_to)
{
    int pos = gtk_notebook_get_current_page(GTK_NOTEBOOK(w->notebook)) + 1;

    g_object_set_data(G_OBJECT(t->page), "crow-tab", t);
    pos = gtk_notebook_insert_page(GTK_NOTEBOOK(w->notebook), t->page, make_tab_label(t), pos);
    gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(w->notebook), t->page, TRUE);
    update_tabs_visible(w);
    crow_window_tab_changed(w, t);
    if (switch_to) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(w->notebook), pos);
        tab_focus(t);
    }
    return t;
}

void
crow_window_close_tab(CrowWindow *w, CrowTab *t)
{
    int n = gtk_notebook_page_num(GTK_NOTEBOOK(w->notebook), t->page);

    if (gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->notebook)) <= 1) {
        gtk_widget_destroy(w->win);   /* era la última: se cierra la ventana */
        return;
    }
    gtk_notebook_remove_page(GTK_NOTEBOOK(w->notebook), n);
    tab_free(t);
    update_tabs_visible(w);
}

void
crow_window_go(CrowWindow *w, GFile *dir, gboolean new_tab)
{
    CrowTab *t = crow_window_current_tab(w);
    if (new_tab || !t)
        crow_window_add_tab(w, dir, !new_tab || !t);
    else
        tab_go(t, dir, TRUE);
}

/* ---- estado de la ventana ------------------------------------------- */

static GtkAction *
act(CrowWindow *w, const char *name)
{
    return gtk_action_group_get_action(w->actions, name);
}

static void
free_space_ready(GObject *src, GAsyncResult *res, gpointer data)
{
    CrowWindow *w = data;
    GError     *err = NULL;
    GFileInfo  *info = g_file_query_filesystem_info_finish(G_FILE(src), res, &err);

    if (!info) {
        if (!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            gtk_label_set_text(GTK_LABEL(w->st_free), "");
        g_error_free(err);
        return;
    }
    if (g_file_info_has_attribute(info, G_FILE_ATTRIBUTE_FILESYSTEM_FREE)) {
        char *s = format_size((goffset)g_file_info_get_attribute_uint64(info,
                                  G_FILE_ATTRIBUTE_FILESYSTEM_FREE));
        char *msg = g_strdup_printf(_("Free: %s"), s);
        gtk_label_set_text(GTK_LABEL(w->st_free), msg);
        g_free(msg);
        g_free(s);
    } else {
        gtk_label_set_text(GTK_LABEL(w->st_free), "");
    }
    g_object_unref(info);
}

static void
query_free_space(CrowWindow *w, CrowTab *t)
{
    if (w->free_cancel) {
        g_cancellable_cancel(w->free_cancel);
        g_object_unref(w->free_cancel);
    }
    w->free_cancel = g_cancellable_new();
    g_file_query_filesystem_info_async(t->dir, G_FILE_ATTRIBUTE_FILESYSTEM_FREE,
                                       G_PRIORITY_LOW, w->free_cancel, free_space_ready, w);
}

static gboolean
status_idle_cb(gpointer data)
{
    CrowWindow *w = data;
    CrowTab    *t = crow_window_current_tab(w);
    goffset     size;
    int         n, shown;
    char       *s, *sz;

    w->status_idle = 0;
    if (!t)
        return FALSE;

    shown = t->n_items - (prefs.show_hidden ? 0 : t->n_hidden);
    if (t->error)
        s = g_strdup("");
    else if (t->find && !t->filter_key) {   /* "120 encontrados (buscando en Fotos…)" */
        char *n = g_strdup_printf(ngettext("%d found", "%d found", t->n_items), t->n_items);
        s = t->find_status ? g_strdup_printf("%s (%s)", n, t->find_status) : g_strdup(n);
        g_free(n);
    }
    else if (t->filter_key)
        s = g_strdup_printf(ngettext("%d of %d item (filtered)", "%d of %d items (filtered)", shown),
                            tab_visible_count(t), shown);
    else if (t->n_hidden && !prefs.show_hidden)
        s = g_strdup_printf(ngettext("%d item (%d hidden)", "%d items (%d hidden)", shown),
                            shown, t->n_hidden);
    else
        s = g_strdup_printf(ngettext("%d item", "%d items", shown), shown);
    gtk_label_set_text(GTK_LABEL(w->st_items), s);
    g_free(s);

    n = tab_selection_info(t, &size);
    if (w->flash) {
        s = g_strdup(w->flash);
    } else if (n == 1) {   /* uno solo: "nombre" (tamaño, tipo), como en PCManFM */
        char    *name, *type;
        gboolean dir = FALSE;
        goffset  one = 0;
        tab_selection_single(t, &name, &dir, &one, &type);
        if (dir)
            s = g_strdup_printf(_("“%s” (%s)"), name ? name : "", type && *type ? type : _("folder"));
        else {
            sz = format_size(one);
            s = type && *type ? g_strdup_printf(_("“%s” (%s, %s)"), name ? name : "", sz, type)
                              : g_strdup_printf(_("“%s” (%s)"), name ? name : "", sz);
            g_free(sz);
        }
        g_free(name);
        g_free(type);
    } else if (n == 0) {
        s = g_strdup("");
    } else if (size == 0) {   /* solo carpetas: no se suman tamaños */
        s = g_strdup_printf(ngettext("%d selected", "%d selected", n), n);
    } else {
        sz = format_size(size);
        s = g_strdup_printf(ngettext("%d selected (%s)", "%d selected (%s)", n), n, sz);
        g_free(sz);
    }
    gtk_label_set_text(GTK_LABEL(w->st_sel), s);
    g_free(s);
    crow_window_update_actions(w);
    return FALSE;
}

void
crow_window_update_status(CrowWindow *w)
{
    /* se junta todo en una sola actualización (al listar llegan muchos) */
    if (!w->status_idle)
        w->status_idle = g_idle_add_full(G_PRIORITY_LOW, status_idle_cb, w, NULL);
}

static void
sync_view_controls(CrowWindow *w)
{
    static const char *views[N_VIEWS] = { "ViewIcons", "ViewDetails", "ViewCompact" };
    int i, idx = 0;

    w->syncing = TRUE;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, views[prefs.view])), TRUE);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "ShowHidden")), prefs.show_hidden);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Thumbnails")), prefs.thumbnails);
    gtk_action_set_sensitive(act(w, "Thumbnails"), prefs.view == VIEW_ICONS);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "SortDesc")), prefs.sort_desc);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "DirsFirst")), prefs.dirs_first);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "SingleClick")), prefs.single_click);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "TerminalFollow")), prefs.terminal_follow);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Sidebar")), prefs.sidebar);
    gtk_radio_action_set_current_value(GTK_RADIO_ACTION(act(w, "SortName")), prefs.sort);
    for (i = 0; i < (int)G_N_ELEMENTS(zoom_steps); i++)
        if (zoom_steps[i] <= prefs.icon_size)
            idx = i;
    gtk_range_set_value(GTK_RANGE(w->zoom), idx);
    gtk_widget_set_sensitive(w->zoom, prefs.view == VIEW_ICONS);
    gtk_action_set_sensitive(act(w, "ZoomIn"),
                             prefs.view == VIEW_ICONS && prefs.icon_size < ICON_SIZE_MAX);
    gtk_action_set_sensitive(act(w, "ZoomOut"),
                             prefs.view == VIEW_ICONS && prefs.icon_size > ICON_SIZE_MIN);
    gtk_action_set_sensitive(act(w, "ZoomNormal"), prefs.view == VIEW_ICONS);
    w->syncing = FALSE;
}

void
crow_window_tab_changed(CrowWindow *w, CrowTab *t)
{
    char *title, *path;

    /* todavía no está en el cuaderno (se está creando) */
    if (gtk_notebook_page_num(GTK_NOTEBOOK(w->notebook), t->page) < 0)
        return;
    title = tab_title(t);
    path = display_path(t->dir);
    gtk_label_set_text(GTK_LABEL(t->label), title);
    gtk_widget_set_tooltip_text(t->label_box, path);
    gtk_notebook_set_menu_label_text(GTK_NOTEBOOK(w->notebook), t->page, title);

    if (t == crow_window_current_tab(w)) {
        char *wt = g_strdup_printf("%s — %s", title, CROW_NAME);
        GFile *parent = g_file_get_parent(t->dir);

        gtk_window_set_title(GTK_WINDOW(w->win), wt);
        g_free(wt);
        if (!gtk_widget_has_focus(w->location))
            gtk_entry_set_text(GTK_ENTRY(w->location), path);
        gtk_action_set_sensitive(act(w, "Back"), t->back != NULL);
        gtk_action_set_sensitive(act(w, "Forward"), t->forward != NULL);
        gtk_action_set_sensitive(act(w, "Up"), parent != NULL);
        if (parent)
            g_object_unref(parent);
        if (t->mode != prefs.view && !t->find)   /* la búsqueda empieza en detallada */
            tab_set_view(t, prefs.view);
        query_free_space(w, t);
        places_select_current(w);
        if (prefs.terminal_follow)   /* si no, la terminal queda donde está */
            term_follow(w, t->dir);
        filter_sync(w, t);
        crow_window_update_status(w);
    }
    g_free(path);
    g_free(title);
}

static void
on_switch_page_after(GtkNotebook *nb, gpointer page, guint num, CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    if (t) {
        crow_window_tab_changed(w, t);
        tab_focus(t);
    }
}

/* ---- avisos y pestañas en dispositivos -------------------------------- */

static gboolean
flash_done(gpointer data)
{
    CrowWindow *w = data;
    w->flash_id = 0;
    g_free(w->flash);
    w->flash = NULL;
    crow_window_update_status(w);
    return FALSE;
}

/* Un aviso tranquilo en la barra de estado durante 8 segundos. */
void
crow_window_flash(CrowWindow *w, const char *msg)
{
    g_free(w->flash);
    w->flash = g_strdup(msg);
    if (w->flash_id)
        g_source_remove(w->flash_id);
    w->flash_id = g_timeout_add_seconds(8, flash_done, w);
    crow_window_update_status(w);
}

static GFile *leave_root;

static void
leave_tab(CrowTab *t)
{
    if (t->dir && (g_file_equal(t->dir, leave_root) || g_file_has_prefix(t->dir, leave_root))) {
        GFile *home = g_file_new_for_path(g_get_home_dir());
        tab_go(t, home, TRUE);
        g_object_unref(home);
    }
}

/* Antes de desmontar (o si sacaron el pendrive): ninguna pestaña puede
 * quedar adentro del dispositivo. */
void
crow_windows_leave(GFile *root)
{
    GList *l;
    leave_root = root;
    for (l = windows; l; l = l->next)
        crow_window_for_each_tab(l->data, leave_tab);
    leave_root = NULL;
}

/* ---- acciones ------------------------------------------------------- */

static void
each_view(CrowTab *t)
{
    tab_set_view(t, prefs.view);
}

static void
each_sort(CrowTab *t)
{
    tab_apply_sort(t);
}

static void
each_hidden(CrowTab *t)
{
    tab_apply_hidden(t);
}

static void
each_icons(CrowTab *t)
{
    if (t->mode == VIEW_ICONS)
        tab_apply_icon_size(t);
}

void
crow_window_set_sort(CrowWindow *w, SortKey key, gboolean desc)
{
    prefs.sort = key;
    prefs.sort_desc = desc;
    crow_window_for_each_tab(w, each_sort);
    sync_view_controls(w);
}

static void
set_icon_size(CrowWindow *w, int size)
{
    size = CLAMP(size, ICON_SIZE_MIN, ICON_SIZE_MAX);
    if (size == prefs.icon_size)
        return;
    prefs.icon_size = size;
    crow_window_for_each_tab(w, each_icons);
    sync_view_controls(w);
}

static void
zoom_step(CrowWindow *w, int dir)
{
    int i, n = G_N_ELEMENTS(zoom_steps);

    if (prefs.view != VIEW_ICONS)
        return;
    if (dir > 0) {
        for (i = 0; i < n; i++)
            if (zoom_steps[i] > prefs.icon_size) {
                set_icon_size(w, zoom_steps[i]);
                return;
            }
    } else {
        for (i = n - 1; i >= 0; i--)
            if (zoom_steps[i] < prefs.icon_size) {
                set_icon_size(w, zoom_steps[i]);
                return;
            }
    }
}

static void
on_zoom_changed(GtkRange *r, CrowWindow *w)
{
    int idx = (int)(gtk_range_get_value(r) + 0.5);
    if (!w->syncing)
        set_icon_size(w, zoom_steps[CLAMP(idx, 0, (int)G_N_ELEMENTS(zoom_steps) - 1)]);
}

static char *
zoom_format(GtkScale *s, double v, gpointer data)
{
    int idx = CLAMP((int)(v + 0.5), 0, (int)G_N_ELEMENTS(zoom_steps) - 1);
    return g_strdup_printf("%d px", zoom_steps[idx]);
}

#define CUR(w) CrowTab *t = crow_window_current_tab(w); if (!t) return

static void a_new_tab(GtkAction *a, CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    GFile   *home = g_file_new_for_path(g_get_home_dir());
    crow_window_add_tab(w, t ? t->dir : home, TRUE);
    g_object_unref(home);
}

static void a_new_window(GtkAction *a, CrowWindow *w)
{
    CrowTab    *t = crow_window_current_tab(w);
    CrowWindow *nw = crow_window_new();
    GFile      *home = g_file_new_for_path(g_get_home_dir());
    crow_window_add_tab(nw, t ? t->dir : home, TRUE);
    gtk_widget_show(nw->win);
    g_object_unref(home);
}

static void a_close_tab(GtkAction *a, CrowWindow *w) { CUR(w); crow_window_close_tab(w, t); }
static void a_close_win(GtkAction *a, CrowWindow *w) { gtk_widget_destroy(w->win); }
static void a_quit(GtkAction *a, CrowWindow *w)      { gtk_widget_destroy(w->win); }
static void a_open(GtkAction *a, CrowWindow *w)      { CUR(w); tab_activate_selection(t, FALSE); }
static void a_select_all(GtkAction *a, CrowWindow *w){ CUR(w); tab_select_all(t); }
static void a_back(GtkAction *a, CrowWindow *w)      { CUR(w); tab_back(t); }
static void a_forward(GtkAction *a, CrowWindow *w)   { CUR(w); tab_forward(t); }
static void a_up(GtkAction *a, CrowWindow *w)        { CUR(w); tab_up(t); }
static void a_reload(GtkAction *a, CrowWindow *w)    { CUR(w); tab_reload(t); }
static void a_zoom_in(GtkAction *a, CrowWindow *w)   { zoom_step(w, +1); }
static void a_zoom_out(GtkAction *a, CrowWindow *w)  { zoom_step(w, -1); }
static void a_zoom_normal(GtkAction *a, CrowWindow *w) { set_icon_size(w, ICON_SIZE_DEFAULT); }

static void a_home(GtkAction *a, CrowWindow *w)
{
    GFile *home = g_file_new_for_path(g_get_home_dir());
    crow_window_go(w, home, FALSE);
    g_object_unref(home);
}

static void a_bookmark(GtkAction *a, CrowWindow *w)
{
    char *title, *msg;
    CUR(w);
    title = tab_title(t);
    if (bookmarks_has(t->dir))
        msg = g_strdup_printf(_("“%s” is already in the bookmarks"), title);
    else {
        bookmarks_add(t->dir);
        msg = g_strdup_printf(_("“%s” added to the bookmarks"), title);
    }
    crow_window_flash(w, msg);
    g_free(msg);
    g_free(title);
}

static void a_focus_sidebar(GtkAction *a, CrowWindow *w)
{
    if (!prefs.sidebar)
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Sidebar")), TRUE);
    gtk_widget_grab_focus(places_view(w));
}

static void a_location(GtkAction *a, CrowWindow *w)
{
    gtk_widget_grab_focus(w->location);
    gtk_editable_select_region(GTK_EDITABLE(w->location), 0, -1);
}

static void a_next_tab(GtkAction *a, CrowWindow *w)
{
    GtkNotebook *nb = GTK_NOTEBOOK(w->notebook);
    int n = gtk_notebook_get_n_pages(nb);
    gtk_notebook_set_current_page(nb, (gtk_notebook_get_current_page(nb) + 1) % n);
}

static void a_prev_tab(GtkAction *a, CrowWindow *w)
{
    GtkNotebook *nb = GTK_NOTEBOOK(w->notebook);
    int n = gtk_notebook_get_n_pages(nb);
    gtk_notebook_set_current_page(nb, (gtk_notebook_get_current_page(nb) + n - 1) % n);
}

static void a_view(GtkRadioAction *a, GtkRadioAction *cur, CrowWindow *w)
{
    if (w->syncing)
        return;
    prefs.view = gtk_radio_action_get_current_value(cur);
    crow_window_for_each_tab(w, each_view);
    sync_view_controls(w);
}

static void
each_density(CrowTab *t)
{
    tab_apply_density(t);
}

static void
each_window_density(gpointer data, gpointer user)
{
    CrowWindow *w = data;
    w->syncing = TRUE;
    gtk_radio_action_set_current_value(GTK_RADIO_ACTION(act(w, "DensityTight")), prefs.density);
    w->syncing = FALSE;
    crow_window_for_each_tab(w, each_density);
}

static void a_density(GtkRadioAction *a, GtkRadioAction *cur, CrowWindow *w)
{
    if (w->syncing)
        return;
    prefs.density = gtk_radio_action_get_current_value(cur);
    g_list_foreach(windows, each_window_density, NULL);   /* en todas las ventanas */
}

static void a_sort(GtkRadioAction *a, GtkRadioAction *cur, CrowWindow *w)
{
    if (w->syncing)
        return;
    crow_window_set_sort(w, gtk_radio_action_get_current_value(cur), prefs.sort_desc);
}

static void a_sort_desc(GtkToggleAction *a, CrowWindow *w)
{
    if (!w->syncing)
        crow_window_set_sort(w, prefs.sort, gtk_toggle_action_get_active(a));
}

static void a_dirs_first(GtkToggleAction *a, CrowWindow *w)
{
    if (w->syncing)
        return;
    prefs.dirs_first = gtk_toggle_action_get_active(a);
    crow_window_for_each_tab(w, each_sort);
}

/* Abrir con un solo clic: para todas las ventanas. */
static void a_single_click(GtkToggleAction *a, CrowWindow *w)
{
    GList *l;

    if (w->syncing)
        return;
    prefs.single_click = gtk_toggle_action_get_active(a);
    for (l = windows; l; l = l->next) {
        CrowWindow *o = l->data;
        o->syncing = TRUE;
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(o, "SingleClick")), prefs.single_click);
        o->syncing = FALSE;
        crow_window_for_each_tab(o, tab_apply_click);
    }
    crow_window_flash(w, prefs.single_click ? _("One click opens files and folders")
                                            : _("Double click opens files and folders"));
}

/* La terminal sigue (o no) a la pestaña al navegar: para todas las ventanas. */
static void a_terminal_follow(GtkToggleAction *a, CrowWindow *w)
{
    GList *l;

    if (w->syncing)
        return;
    prefs.terminal_follow = gtk_toggle_action_get_active(a);
    for (l = windows; l; l = l->next) {
        CrowWindow *o = l->data;
        o->syncing = TRUE;
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(o, "TerminalFollow")), prefs.terminal_follow);
        o->syncing = FALSE;
    }
    crow_window_flash(w, prefs.terminal_follow
                         ? _("The terminal follows the folder you browse")
                         : _("The terminal stays where it is (Shift+F4 brings it here)"));
}

/* Llevar la terminal a la carpeta de la pestaña, a pedido. */
static void a_terminal_here(GtkAction *a, CrowWindow *w)
{
    term_go_here(w);
}

static void a_hidden(GtkToggleAction *a, CrowWindow *w)
{
    if (w->syncing)
        return;
    prefs.show_hidden = gtk_toggle_action_get_active(a);
    crow_window_for_each_tab(w, each_hidden);
}

static void
each_thumbs(CrowTab *t)
{
    tab_apply_thumbnails(t);
}

static void a_thumbnails(GtkToggleAction *a, CrowWindow *w)
{
    if (w->syncing)
        return;
    prefs.thumbnails = gtk_toggle_action_get_active(a);
    crow_window_for_each_tab(w, each_thumbs);
}

static void a_terminal_prefs(GtkAction *a, CrowWindow *w)
{
    term_prefs_dialog(w);
}

static void a_terminal(GtkToggleAction *a, CrowWindow *w)
{
    if (!w->syncing)
        term_set_visible(w, gtk_toggle_action_get_active(a));
}

void
crow_window_terminal_shown(CrowWindow *w, gboolean on)
{
    w->syncing = TRUE;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Terminal")), on);
    w->syncing = FALSE;
}

static void a_open_terminal(GtkAction *a, CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    term_open_external(GTK_WINDOW(w->win), t ? t->dir : NULL);
}

/* Las carpetas elegidas (no los archivos); NULL si no hay ninguna. */
static GList *
selected_dirs(CrowTab *t)
{
    GList *files = tab_selected_files(t), *l, *dirs = NULL;

    for (l = files; l; l = l->next)
        if (g_file_query_file_type(l->data, G_FILE_QUERY_INFO_NONE, NULL) == G_FILE_TYPE_DIRECTORY)
            dirs = g_list_prepend(dirs, g_object_ref(l->data));
    g_list_free_full(files, g_object_unref);
    return g_list_reverse(dirs);
}

/* Abrir las carpetas elegidas, cada una en una ventana nueva. */
static void a_open_window(GtkAction *a, CrowWindow *w)
{
    GList *dirs, *l;
    CUR(w);

    dirs = selected_dirs(t);
    for (l = dirs; l; l = l->next) {
        CrowWindow *nw = crow_window_new();
        crow_window_add_tab(nw, l->data, TRUE);
        gtk_widget_show(nw->win);
    }
    g_list_free_full(dirs, g_object_unref);
}

/* Una terminal (afuera) en la carpeta elegida. */
static void a_open_in_terminal(GtkAction *a, CrowWindow *w)
{
    GList *dirs, *l;
    CUR(w);

    dirs = selected_dirs(t);
    for (l = dirs; l; l = l->next)
        term_open_external(GTK_WINDOW(w->win), l->data);
    g_list_free_full(dirs, g_object_unref);
}

/* Las rutas de lo elegido, una por renglón, a los dos portapapeles: el
 * de Ctrl+V y el del botón del medio. */
static void a_copy_path(GtkAction *a, CrowWindow *w)
{
    GList   *files, *l;
    GString *s = g_string_new(NULL);
    int      n = 0;
    char    *msg;
    CUR(w);

    files = tab_selected_files(t);
    if (!files)   /* sin nada elegido: la carpeta actual */
        files = g_list_prepend(NULL, g_object_ref(t->dir));
    for (l = files; l; l = l->next) {
        char *p = g_file_get_path(l->data);
        if (!p)
            p = g_file_get_uri(l->data);
        if (s->len)
            g_string_append_c(s, '\n');
        g_string_append(s, p);
        g_free(p);
        n++;
    }
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), s->str, s->len);
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_PRIMARY), s->str, s->len);
    msg = g_strdup_printf(ngettext("Path copied", "%d paths copied", n), n);
    crow_window_flash(w, msg);
    g_free(msg);
    g_string_free(s, TRUE);
    g_list_free_full(files, g_object_unref);
}

/* Las carpetas elegidas, a los marcadores. */
static void a_bookmark_selected(GtkAction *a, CrowWindow *w)
{
    GList *dirs, *l;
    int    added = 0;
    char  *msg;
    CUR(w);

    dirs = selected_dirs(t);
    for (l = dirs; l; l = l->next)
        if (!bookmarks_has(l->data)) {
            bookmarks_add(l->data);
            added++;
        }
    if (dirs) {
        msg = added ? g_strdup_printf(ngettext("%d folder added to the bookmarks",
                                               "%d folders added to the bookmarks", added), added)
                    : g_strdup(_("Already in the bookmarks"));
        crow_window_flash(w, msg);
        g_free(msg);
    }
    g_list_free_full(dirs, g_object_unref);
}

/* Pegar adentro de la carpeta elegida (no en la que se está viendo). */
static void a_paste_into(GtkAction *a, CrowWindow *w)
{
    GList *dirs;
    CUR(w);

    dirs = selected_dirs(t);
    if (dirs && !dirs->next)
        clip_paste(w, dirs->data);
    g_list_free_full(dirs, g_object_unref);
}

static void a_sidebar(GtkToggleAction *a, CrowWindow *w)
{
    prefs.sidebar = gtk_toggle_action_get_active(a);
    gtk_widget_set_visible(w->sidebar, prefs.sidebar);
}

/* ---- archivos: abrir con, renombrar, papelera, carpeta nueva --------- */

static void a_open_tab(GtkAction *a, CrowWindow *w) { CUR(w); tab_activate_selection(t, TRUE); }

static void a_open_with(GtkAction *a, CrowWindow *w)
{
    GList   *files;
    char    *type;
    gboolean has_dir, has_file;
    CUR(w);

    files = tab_selected_files(t);
    type = tab_selection_type(t, &has_dir, &has_file);
    if (files) {
        /* tipos distintos (un JPG y un PNG): arriba, las que sirven para todos */
        char **types = !type && has_file && !has_dir ? tab_selection_types(t) : NULL;
        open_with_dialog(GTK_WINDOW(w->win), files, has_dir && !has_file ? "inode/directory" : type,
                         types);
        g_strfreev(types);
    }
    g_free(type);
    g_list_free_full(files, g_object_unref);
}

static void a_rename(GtkAction *a, CrowWindow *w)
{
    GList *files;
    char  *name;
    CUR(w);

    files = tab_selected_files(t);
    if (files && !files->next) {
        name = rename_file(GTK_WINDOW(w->win), files->data);
        if (name && t->find) {   /* una búsqueda no tiene monitor: se cambia la fila a mano */
            GFile *parent = g_file_get_parent(files->data);
            GFile *now = g_file_get_child(parent, name);
            tab_find_renamed(t, files->data, now);
            g_object_unref(now);
            g_object_unref(parent);
        } else {
            tab_select_when_ready(t, name);
        }
        g_free(name);
    }
    g_list_free_full(files, g_object_unref);
}

/* ¿Mandar a la papelera? (Supr). Enter acepta. */
static gboolean
confirm_trash(GtkWindow *parent, GList *files)
{
    GtkWidget *d, *b;
    int        n = g_list_length(files), r;

    if (n == 1) {
        char *base = g_file_get_basename(files->data);
        char *what = g_filename_display_name(base);
        d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                   _("Move “%s” to the trash?"), what);
        g_free(what);
        g_free(base);
    } else {
        d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                   ngettext("Move %d item to the trash?",
                                            "Move %d items to the trash?", n), n);
    }
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s",
        _("They can be recovered from the trash. Shift+Delete deletes them for good, "
          "without asking."));
    gtk_dialog_add_button(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL);
    b = gtk_dialog_add_button(GTK_DIALOG(d), _("Move to the _Trash"), GTK_RESPONSE_ACCEPT);
    gtk_button_set_image(GTK_BUTTON(b), gtk_image_new_from_icon_name("user-trash", GTK_ICON_SIZE_BUTTON));
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    gtk_window_set_title(GTK_WINDOW(d), CROW_NAME);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_ACCEPT;
}

static void a_trash(GtkAction *a, CrowWindow *w)
{
    GList *files;
    CUR(w);

    files = tab_selected_files(t);
    if (files && confirm_trash(GTK_WINDOW(w->win), files) &&
        trash_files(GTK_WINDOW(w->win), files) > 0)
        crow_windows_files_changed();
    g_list_free_full(files, g_object_unref);
}

static void a_copy(GtkAction *a, CrowWindow *w)
{
    GList *files;
    CUR(w);
    files = tab_selected_files(t);
    if (files)
        clip_set(files, FALSE);
    g_list_free_full(files, g_object_unref);
}

static void a_cut(GtkAction *a, CrowWindow *w)
{
    GList *files;
    CUR(w);
    files = tab_selected_files(t);
    if (files)
        clip_set(files, TRUE);
    g_list_free_full(files, g_object_unref);
}

static void a_paste(GtkAction *a, CrowWindow *w)
{
    CUR(w);
    clip_paste(w, t->dir);
}

/* Borrar del todo. Con Mayús+Supr, directo (sin preguntar); desde el
 * menú o el clic derecho, pregunta (un clic de más no borra nada). */
static void a_delete(GtkAction *a, CrowWindow *w)
{
    GList    *files;
    GdkEvent *ev = gtk_get_current_event();
    gboolean  ask = !ev || ev->type != GDK_KEY_PRESS;
    CUR(w);

    if (ev)
        gdk_event_free(ev);
    files = tab_selected_files(t);
    delete_files(GTK_WINDOW(w->win), files, ask);
    g_list_free_full(files, g_object_unref);
}

/* ---- comprimir y extraer ------------------------------------------- */

/* ¿Todo lo elegido se puede extraer? (hasta 200: más no tiene sentido) */
static gboolean
all_archives(GList *files)
{
    GList *l;
    int    n = 0;
    if (!files)
        return FALSE;
    for (l = files; l; l = l->next)
        if (++n > 200 || !archive_can_extract(l->data))
            return FALSE;
    return TRUE;
}

static void a_compress(GtkAction *a, CrowWindow *w)
{
    GList *files;
    CUR(w);
    files = tab_selected_files(t);
    archive_compress_dialog(GTK_WINDOW(w->win), t->dir, files);
    g_list_free_full(files, g_object_unref);
}

static void a_extract_here(GtkAction *a, CrowWindow *w)
{
    GList *files;
    CUR(w);
    files = tab_selected_files(t);
    if (all_archives(files))
        archive_extract(GTK_WINDOW(w->win), files, t->dir);
    g_list_free_full(files, g_object_unref);
}

static void a_extract_to(GtkAction *a, CrowWindow *w)
{
    GList *files;
    CUR(w);
    files = tab_selected_files(t);
    if (all_archives(files))
        archive_extract_to_dialog(GTK_WINDOW(w->win), files, t->dir);
    g_list_free_full(files, g_object_unref);
}

static void a_open_archiver(GtkAction *a, CrowWindow *w)
{
    GList *files;
    CUR(w);
    files = tab_selected_files(t);
    if (all_archives(files))
        archive_open_in_manager(GTK_WINDOW(w->win), files);
    g_list_free_full(files, g_object_unref);
}

static GFile   *done_dest;    /* para select_in_tab (hilo principal) */
static GList   *done_names;
static gboolean done_seen;

static void
select_in_tab(CrowTab *t)
{
    if (t->dir && g_file_equal(t->dir, done_dest)) {
        tab_select_when_ready(t, done_names->data);
        done_seen = TRUE;
    }
}

int
crow_window_count(void)
{
    return n_windows;
}

/* Terminó una tarea. Se mira cómo están las pestañas AHORA (pudieron
 * cambiar de carpeta o cerrarse mientras se copiaba): en las que muestran
 * el destino queda seleccionado lo pegado. Si fue una tarea larga y
 * ninguna lo muestra, se abre una pestaña nueva, sin cambiar a ella. */
void
crow_window_job_done(GtkWindow *win, GFile *dest, GList *names, gboolean long_job)
{
    CrowWindow *w = g_object_get_data(G_OBJECT(win), "crow-window");

    if (!w || !names)
        return;   /* la ventana ya no existe: no hay nada que actualizar */
    done_dest = dest;
    done_names = names;
    done_seen = FALSE;
    crow_window_for_each_tab(w, select_in_tab);
    if (!done_seen && long_job) {
        CrowTab *t = crow_window_add_tab(w, dest, FALSE);
        g_free(t->select_after);
        t->select_after = g_strdup(names->data);
    }
    done_dest = NULL;
    done_names = NULL;
}

static void a_new_folder(GtkAction *a, CrowWindow *w)
{
    char *name;
    CUR(w);

    name = new_folder(GTK_WINDOW(w->win), t->dir);
    tab_select_when_ready(t, name);
    g_free(name);
}

static void a_properties(GtkAction *a, CrowWindow *w)
{
    GList *files;
    CUR(w);

    files = tab_selected_files(t);
    if (!files)   /* sin nada elegido: la carpeta actual */
        files = g_list_prepend(NULL, g_object_ref(t->dir));
    props_show(GTK_WINDOW(w->win), files);
    g_list_free_full(files, g_object_unref);
}

static void
on_open_with_app(GtkMenuItem *mi, CrowWindow *w)
{
    GAppInfo *app = g_object_get_data(G_OBJECT(mi), "app");
    GList    *files;
    CUR(w);

    files = tab_selected_files(t);
    launch_with(GTK_WINDOW(w->win), app, files);
    g_list_free_full(files, g_object_unref);
}

static GtkWidget *
action_item(CrowWindow *w, const char *name)
{
    return gtk_action_create_menu_item(act(w, name));
}

/* Las aplicaciones, cada una con su ícono, para abrir lo elegido. */
static void
app_items(GtkWidget *shell, GList *apps, CrowWindow *w)
{
    GList *l;

    for (l = apps; l; l = l->next) {
        GAppInfo  *app = l->data;
        GtkWidget *it = gtk_image_menu_item_new_with_label(g_app_info_get_name(app));
        GIcon     *icon = g_app_info_get_icon(app);
        if (icon)
            gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(it),
                gtk_image_new_from_gicon(icon, GTK_ICON_SIZE_MENU));
        gtk_image_menu_item_set_always_show_image(GTK_IMAGE_MENU_ITEM(it), TRUE);
        g_object_set_data_full(G_OBJECT(it), "app", g_object_ref(app), g_object_unref);
        g_signal_connect(it, "activate", G_CALLBACK(on_open_with_app), w);
        gtk_menu_shell_append(GTK_MENU_SHELL(shell), it);
    }
}

/* Menú del clic derecho: sobre elementos o sobre el fondo de la carpeta. */
void
crow_window_popup(CrowWindow *w, GdkEventButton *ev, gboolean on_item)
{
    GtkWidget *menu = gtk_menu_new();
    GtkWidget *m;
    CrowTab   *t = crow_window_current_tab(w);

    if (!t)
        return;
#define ADD(x) gtk_menu_shell_append(GTK_MENU_SHELL(menu), (x))
#define SEP()  ADD(gtk_separator_menu_item_new())
    if (on_item) {
        gboolean has_dir, has_file;
        char    *type = tab_selection_type(t, &has_dir, &has_file);
        GList   *apps = NULL;

        /* el orden es el de PCManFM, para que pasar de uno al otro sea fácil;
         * lo que es solo de CrowFiler va en el lugar más parecido */
        ADD(action_item(w, "Open"));
        if (has_dir && !has_file) {
            /* carpetas: Abrir · pestaña nueva · ventana nueva · terminal,
             * y Abrir con ▸ en un submenú */
            GtkWidget *sub = gtk_menu_new();
            ADD(action_item(w, "OpenNewTab"));
            ADD(action_item(w, "OpenNewWindow"));
            ADD(action_item(w, "OpenInTerminal"));
            if (t->find)
                ADD(action_item(w, "OpenContainer"));
            SEP();
            apps = apps_for_type("inode/directory");
            app_items(sub, apps, w);
            if (apps)
                gtk_menu_shell_append(GTK_MENU_SHELL(sub), gtk_separator_menu_item_new());
            gtk_menu_shell_append(GTK_MENU_SHELL(sub), action_item(w, "OpenWith"));
            m = gtk_menu_item_new_with_mnemonic(_("Open Wit_h"));
            gtk_menu_item_set_submenu(GTK_MENU_ITEM(m), sub);
            ADD(m);
            SEP();
            ADD(action_item(w, "BookmarkSelected"));
            ADD(action_item(w, "Compress"));
        } else {
            /* archivos: Abrir · las aplicaciones del tipo, a la vista ·
             * Abrir con otra aplicación… */
            if (has_file && !has_dir) {
                if (type)
                    apps = apps_for_type(type);
                else {   /* tipos distintos: las que sirven para todos (el GIMP para
                          * un JPG, un PNG y un TIFF juntos) */
                    char **types = tab_selection_types(t);
                    apps = apps_for_types(types);
                    g_strfreev(types);
                }
                app_items(menu, apps, w);
            }
            ADD(action_item(w, "OpenWith"));
            if (t->find)
                ADD(action_item(w, "OpenContainer"));
            SEP();
            if (gtk_action_get_sensitive(act(w, "ExtractHere"))) {
                ADD(action_item(w, "ExtractHere"));
                ADD(action_item(w, "ExtractTo"));
                if (gtk_action_get_visible(act(w, "OpenArchiver")))
                    ADD(action_item(w, "OpenArchiver"));
            }
            ADD(action_item(w, "Compress"));
        }
        g_list_free_full(apps, g_object_unref);
        g_free(type);
        SEP();
        ADD(action_item(w, "Cut"));
        ADD(action_item(w, "Copy"));
        if (has_dir && !has_file && gtk_action_get_sensitive(act(w, "PasteInto")))
            ADD(action_item(w, "PasteInto"));
        ADD(action_item(w, "Trash"));
        ADD(action_item(w, "Delete"));
        ADD(action_item(w, "CopyPath"));
        SEP();
        ADD(action_item(w, "Rename"));
        SEP();
        ADD(action_item(w, "Properties"));
    } else {
        GtkWidget *sub = gtk_menu_new();
        static const char *sorts[] = { "SortName", "SortSize", "SortType", "SortMtime",
                                       NULL, "SortDesc", "DirsFirst" };
        int i;

        if (!t->find) {   /* una búsqueda no es una carpeta donde crear o pegar */
            ADD(action_item(w, "NewFolder"));
            ADD(action_item(w, "Paste"));
            SEP();
        } else {
            ADD(action_item(w, "Search"));
            SEP();
        }
        ADD(action_item(w, "SelectAll"));
        ADD(action_item(w, "ShowHidden"));
        m = gtk_menu_item_new_with_mnemonic(_("_Sort by"));
        for (i = 0; i < (int)G_N_ELEMENTS(sorts); i++)
            gtk_menu_shell_append(GTK_MENU_SHELL(sub), sorts[i] ? action_item(w, sorts[i])
                                                                : gtk_separator_menu_item_new());
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(m), sub);
        ADD(m);
        ADD(action_item(w, "Reload"));
        SEP();
        ADD(action_item(w, "Properties"));
    }
#undef ADD
#undef SEP
    gtk_widget_show_all(menu);
    g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev ? ev->button : 0,
                   ev ? ev->time : gtk_get_current_event_time());
}

void
crow_window_update_actions(CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    goffset  size;
    int      n = t ? tab_selection_info(t, &size) : 0;

    gtk_action_set_sensitive(act(w, "Open"), n > 0);
    gtk_action_set_sensitive(act(w, "OpenNewTab"), n > 0);
    gtk_action_set_sensitive(act(w, "OpenWith"), n > 0);
    gtk_action_set_sensitive(act(w, "Rename"), n == 1);
    gtk_action_set_sensitive(act(w, "Trash"), n > 0);
    gtk_action_set_sensitive(act(w, "Delete"), n > 0);
    gtk_action_set_sensitive(act(w, "Copy"), n > 0);
    gtk_action_set_sensitive(act(w, "Cut"), n > 0);
    gtk_action_set_sensitive(act(w, "Compress"), n > 0);
    gtk_action_set_visible(act(w, "OpenContainer"), t && t->find);
    gtk_action_set_sensitive(act(w, "OpenContainer"), t && t->find && n > 0);
    gtk_action_set_sensitive(act(w, "NewFolder"), t && !t->find);
    {   /* lo que es solo para carpetas */
        gboolean has_dir = FALSE, has_file = FALSE;
        if (n > 0 && n <= 200)
            g_free(tab_selection_type(t, &has_dir, &has_file));
        else if (n > 200)
            has_dir = TRUE;   /* muchos: se averigua al usarlo */
        gtk_action_set_sensitive(act(w, "OpenNewWindow"), has_dir);
        gtk_action_set_sensitive(act(w, "OpenInTerminal"), has_dir);
        gtk_action_set_sensitive(act(w, "BookmarkSelected"), has_dir);
        gtk_action_set_sensitive(act(w, "PasteInto"), n == 1 && has_dir);
    }
    {
        gboolean arc = FALSE;
        if (n > 0 && n <= 200) {
            GList *files = tab_selected_files(t);
            arc = all_archives(files);
            g_list_free_full(files, g_object_unref);
        }
        gtk_action_set_sensitive(act(w, "ExtractHere"), arc);
        gtk_action_set_sensitive(act(w, "ExtractTo"), arc);
        gtk_action_set_sensitive(act(w, "OpenArchiver"), arc);
    }
}

static void a_about(GtkAction *a, CrowWindow *w)
{
    /* toda la información en el recuadro principal, igual en los cinco
     * programas: sin botones de créditos ni de licencia */
    char *info = g_strdup_printf("%s\n%s", "Copyright © 2026 Santiago Roland Alvarez (@asterismo)",
                                 _("License: GNU GPL version 3 or later"));
    /* el logo grande (el animal con su objeto), no el ícono de la ventana */
    GdkPixbuf *logo = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), "crowfiler-logo",
                                               128, 0, NULL);
    gtk_show_about_dialog(GTK_WINDOW(w->win),
        "program-name", CROW_NAME,
        "version", CROW_VERSION,
        "logo", logo,
        "comments", _("The crow remembers where it stashed every thing.\n"
                      "A lightweight file manager in GTK2."),
        "copyright", info,
        "website", "https://github.com/asterismo",
        "website-label", "github.com/asterismo",
        NULL);
    if (logo)
        g_object_unref(logo);
    g_free(info);
}

static const GtkActionEntry entries[] = {
    { "FileMenu", NULL, N_("_File"), NULL, NULL, NULL },
    { "EditMenu", NULL, N_("_Edit"), NULL, NULL, NULL },
    { "ViewMenu", NULL, N_("_View"), NULL, NULL, NULL },
    { "SortMenu", NULL, N_("_Sort by"), NULL, NULL, NULL },
    { "DensityMenu", NULL, N_("S_pacing"), NULL, NULL, NULL },
    { "GoMenu",   NULL, N_("_Go"), NULL, NULL, NULL },
    { "HelpMenu", NULL, N_("_Help"), NULL, NULL, NULL },

    { "NewTab",    "tab-new",          N_("New _Tab"),    "<control>T", N_("Open a new tab here"), G_CALLBACK(a_new_tab) },
    { "NewWindow", "window-new",       N_("New _Window"), "<control>N", NULL, G_CALLBACK(a_new_window) },
    { "Open",      GTK_STOCK_OPEN,     N_("_Open"),       "", NULL, G_CALLBACK(a_open) },
    { "OpenNewTab", "tab-new",         N_("Open in New _Tab"), "<control>Return", NULL, G_CALLBACK(a_open_tab) },
    { "OpenNewWindow", "window-new",   N_("Open in New _Window"), "<shift>Return", NULL, G_CALLBACK(a_open_window) },
    { "OpenInTerminal", "utilities-terminal", N_("Open in Termina_l"), "<control><shift>T", N_("A terminal window in the selected folder"), G_CALLBACK(a_open_in_terminal) },
    { "OpenWith",  NULL,               N_("Open With _Other Application…"), "<control><shift>O", NULL, G_CALLBACK(a_open_with) },
    { "OpenContainer", "folder-open",  N_("Open Containing _Folder"), "<control><alt>O", N_("Go to the folder of the result, with it selected"), G_CALLBACK(a_open_container) },
    { "Compress",  "package-x-generic", N_("_Compress…"), "<control><shift>C", N_("Make an archive with the selected items"), G_CALLBACK(a_compress) },
    { "ExtractHere", NULL,             N_("E_xtract Here"), "<control><shift>E", NULL, G_CALLBACK(a_extract_here) },
    { "ExtractTo", NULL,               N_("Extract _To…"), "<control><shift>X", NULL, G_CALLBACK(a_extract_to) },
    { "OpenArchiver", NULL,            N_("Open in the Archive Manager"), "<control><shift>A", NULL, G_CALLBACK(a_open_archiver) },
    { "OpenTerminal", "utilities-terminal", N_("Open a Te_rminal Here"), "<control><alt>T", NULL, G_CALLBACK(a_open_terminal) },
    { "TerminalPrefs", "preferences-desktop-font", N_("Terminal _Appearance…"), "<control><shift>F4", N_("Colors and font of the terminal below"), G_CALLBACK(a_terminal_prefs) },
    { "TerminalHere", NULL, N_("Terminal to This _Folder"), "<shift>F4", N_("The terminal below goes to the folder of this tab (cd)"), G_CALLBACK(a_terminal_here) },
    { "NewFolder", "folder-new",       N_("New _Folder…"), "<control><shift>N", NULL, G_CALLBACK(a_new_folder) },
    { "Properties", GTK_STOCK_PROPERTIES, N_("P_roperties"), "<alt>Return", NULL, G_CALLBACK(a_properties) },
    { "Rename",    NULL,               N_("_Rename…"),    "F2", NULL, G_CALLBACK(a_rename) },
    { "Trash",     "user-trash",       N_("Move to the _Trash"), "Delete", NULL, G_CALLBACK(a_trash) },
    { "Delete",    GTK_STOCK_DELETE,   N_("_Delete Permanently"), "<shift>Delete", N_("Without going through the trash (Shift+Delete doesn't ask)"), G_CALLBACK(a_delete) },
    { "Cut",       GTK_STOCK_CUT,      N_("Cu_t"),        "<control>X", NULL, G_CALLBACK(a_cut) },
    { "Copy",      GTK_STOCK_COPY,     N_("_Copy"),       "<control>C", NULL, G_CALLBACK(a_copy) },
    { "Paste",     GTK_STOCK_PASTE,    N_("_Paste"),      "<control>V", NULL, G_CALLBACK(a_paste) },
    { "PasteInto", GTK_STOCK_PASTE,    N_("Paste _Into Folder"), "<control><shift>V", N_("Paste inside the selected folder"), G_CALLBACK(a_paste_into) },
    { "CopyPath",  NULL,               N_("Copy _Path(s)"), "<control><alt>C", N_("The full path of the selected items, as text"), G_CALLBACK(a_copy_path) },
    { "CloseTab",  GTK_STOCK_CLOSE,    N_("_Close Tab"),  "<control>W", NULL, G_CALLBACK(a_close_tab) },
    { "CloseWin",  NULL,               N_("Close Win_dow"), "<control><shift>W", NULL, G_CALLBACK(a_close_win) },
    { "Quit",      GTK_STOCK_QUIT,     N_("_Quit"),       "<control>Q", NULL, G_CALLBACK(a_quit) },

    { "SelectAll", GTK_STOCK_SELECT_ALL, N_("Select _All"), "<control>A", NULL, G_CALLBACK(a_select_all) },
    { "Filter",    GTK_STOCK_FIND,     N_("_Filter…"),    "<control>F", N_("Show only the names that contain a text"), G_CALLBACK(a_filter) },
    { "Search",    "system-search",    N_("_Search Files…"), "<control><shift>F", N_("Search by name, text, size or date, like find"), G_CALLBACK(a_search) },
    { "Shortcuts", NULL,               N_("_Keyboard Shortcuts"), "F1", NULL, G_CALLBACK(a_shortcuts) },

    { "ZoomIn",     GTK_STOCK_ZOOM_IN,  N_("_Larger Icons"),  "<control>plus", N_("Larger icons"), G_CALLBACK(a_zoom_in) },
    { "ZoomOut",    GTK_STOCK_ZOOM_OUT, N_("S_maller Icons"), "<control>minus", N_("Smaller icons"), G_CALLBACK(a_zoom_out) },
    { "ZoomNormal", GTK_STOCK_ZOOM_100, N_("_Normal Size"),   "<control>0", NULL, G_CALLBACK(a_zoom_normal) },
    { "Reload",     GTK_STOCK_REFRESH,  N_("_Reload"),        "F5", N_("Reload this folder"), G_CALLBACK(a_reload) },

    { "Back",     GTK_STOCK_GO_BACK,    N_("_Back"),    "<alt>Left",  N_("Go to the previous folder"), G_CALLBACK(a_back) },
    { "Forward",  GTK_STOCK_GO_FORWARD, N_("_Forward"), "<alt>Right", N_("Go to the next folder"), G_CALLBACK(a_forward) },
    { "Up",       GTK_STOCK_GO_UP,      N_("_Up"),      "<alt>Up",    N_("Go to the parent folder"), G_CALLBACK(a_up) },
    { "Home",     GTK_STOCK_HOME,       N_("_Home Folder"), "<alt>Home", N_("Go to your home folder"), G_CALLBACK(a_home) },
    { "Location", NULL,                 N_("_Location…"), "<control>L", NULL, G_CALLBACK(a_location) },
    { "Bookmark", "bookmark-new",       N_("_Bookmark This Folder"), "<control>D", NULL, G_CALLBACK(a_bookmark) },
    { "BookmarkSelected", "bookmark-new", N_("_Add to Bookmarks"), "<control><shift>D", N_("Add the selected folders to the bookmarks"), G_CALLBACK(a_bookmark_selected) },
    { "FocusSidebar", NULL,             N_("Go to the Side _Panel"), "<control>F6", NULL, G_CALLBACK(a_focus_sidebar) },
    { "NextTab",  NULL,                 N_("_Next Tab"),  "<control>Page_Down", NULL, G_CALLBACK(a_next_tab) },
    { "PrevTab",  NULL,                 N_("_Previous Tab"), "<control>Page_Up", NULL, G_CALLBACK(a_prev_tab) },

    { "About",    GTK_STOCK_ABOUT,      N_("_About"),   NULL, NULL, G_CALLBACK(a_about) },
};

static const GtkToggleActionEntry toggles[] = {
    { "Thumbnails", NULL, N_("_Thumbnails"),    "<control>M", N_("Show image and video thumbnails"), G_CALLBACK(a_thumbnails), TRUE },
    { "ShowHidden", NULL, N_("_Hidden Files"),  "<control>H", N_("Show hidden files"), G_CALLBACK(a_hidden), FALSE },
    { "ToolbarCompact", NULL, N_("_Compact Toolbar"), TBSTYLE_ACCEL, N_("Only small icons in the toolbar, without the names"), NULL, FALSE },
    { "Sidebar",    NULL, N_("Side _Panel"),    "F9", NULL, G_CALLBACK(a_sidebar), TRUE },
    { "Terminal",   "utilities-terminal", N_("T_erminal"), "F4", N_("A terminal below, in this folder"), G_CALLBACK(a_terminal), FALSE },
    { "SortDesc",   NULL, N_("_Descending"),    NULL, NULL, G_CALLBACK(a_sort_desc), FALSE },
    { "DirsFirst",  NULL, N_("_Folders First"), NULL, NULL, G_CALLBACK(a_dirs_first), TRUE },
    { "TerminalFollow", NULL, N_("Terminal _Follows the Folder"), "<control><alt>F", N_("When you browse, the terminal below changes folder too (it erases what you were typing)"), G_CALLBACK(a_terminal_follow), FALSE },
    { "SingleClick", NULL, N_("Open With a Single C_lick"), "<control><alt>U", N_("One click opens files and folders, like links; Ctrl or Shift + click only selects"), G_CALLBACK(a_single_click), FALSE },
};

static const GtkRadioActionEntry view_entries[] = {
    { "ViewIcons",   NULL, N_("_Icons"),   "<control>1", N_("Icon view"), VIEW_ICONS },
    { "ViewDetails", NULL, N_("_Details"), "<control>2", N_("Detailed list"), VIEW_DETAILS },
    { "ViewCompact", NULL, N_("_Compact"), "<control>3", N_("Compact list"), VIEW_COMPACT },
};

static const GtkRadioActionEntry density_entries[] = {
    { "DensityTight",  NULL, N_("_Tight"), "<control><alt>1", N_("Less space between icons"), 0 },
    { "DensityNormal", NULL, N_("_Normal"),  "<control><alt>2", N_("Spacing like PCManFM"), 1 },
    { "DensityLoose",  NULL, N_("_Loose"),   "<control><alt>3", N_("More space between icons"), 2 },
};

static const GtkRadioActionEntry sort_entries[] = {
    { "SortName",  NULL, N_("_Name"),     NULL, NULL, SORT_NAME },
    { "SortSize",  NULL, N_("_Size"),     NULL, NULL, SORT_SIZE },
    { "SortType",  NULL, N_("_Type"),     NULL, NULL, SORT_TYPE },
    { "SortMtime", NULL, N_("_Modified"), NULL, NULL, SORT_MTIME },
};

static const char *ui_xml =
"<ui>"
" <menubar name='Menu'>"
"  <menu action='FileMenu'>"
"   <menuitem action='NewTab'/><menuitem action='NewWindow'/>"
"   <separator/><menuitem action='Open'/><menuitem action='OpenNewTab'/><menuitem action='OpenNewWindow'/>"
"   <menuitem action='OpenWith'/>"
"   <menuitem action='OpenContainer'/>"
"   <separator/><menuitem action='Compress'/><menuitem action='ExtractHere'/><menuitem action='ExtractTo'/>"
"   <menuitem action='OpenArchiver'/>"
"   <separator/><menuitem action='OpenTerminal'/><menuitem action='OpenInTerminal'/>"
"   <separator/><menuitem action='NewFolder'/><menuitem action='Properties'/>"
"   <separator/><menuitem action='CloseTab'/><menuitem action='CloseWin'/><menuitem action='Quit'/>"
"  </menu>"
"  <menu action='EditMenu'><menuitem action='Cut'/><menuitem action='Copy'/><menuitem action='Paste'/>"
"   <menuitem action='PasteInto'/><menuitem action='CopyPath'/>"
"   <separator/><menuitem action='Rename'/><menuitem action='Trash'/><menuitem action='Delete'/>"
"   <separator/><menuitem action='SelectAll'/>"
"   <separator/><menuitem action='Filter'/><menuitem action='Search'/></menu>"
"  <menu action='ViewMenu'>"
"   <menuitem action='ViewIcons'/><menuitem action='ViewDetails'/><menuitem action='ViewCompact'/>"
"   <separator/><menuitem action='Thumbnails'/><menuitem action='ZoomIn'/><menuitem action='ZoomOut'/><menuitem action='ZoomNormal'/>"
"   <menu action='DensityMenu'><menuitem action='DensityTight'/><menuitem action='DensityNormal'/><menuitem action='DensityLoose'/></menu>"
"   <separator/>"
"   <menu action='SortMenu'>"
"    <menuitem action='SortName'/><menuitem action='SortSize'/>"
"    <menuitem action='SortType'/><menuitem action='SortMtime'/>"
"    <separator/><menuitem action='SortDesc'/><menuitem action='DirsFirst'/>"
"   </menu>"
"   <menuitem action='ShowHidden'/><menuitem action='Sidebar'/><menuitem action='Terminal'/>"
"   <menuitem action='TerminalHere'/><menuitem action='TerminalFollow'/><menuitem action='TerminalPrefs'/>"
"   <menuitem action='ToolbarCompact'/><menuitem action='SingleClick'/>"
"   <separator/><menuitem action='Reload'/>"
"  </menu>"
"  <menu action='GoMenu'>"
"   <menuitem action='Back'/><menuitem action='Forward'/><menuitem action='Up'/>"
"   <menuitem action='Home'/><separator/><menuitem action='Location'/>"
"   <menuitem action='Bookmark'/><menuitem action='BookmarkSelected'/><menuitem action='FocusSidebar'/>"
"   <separator/><menuitem action='NextTab'/><menuitem action='PrevTab'/>"
"  </menu>"
"  <menu action='HelpMenu'><menuitem action='Shortcuts'/><menuitem action='About'/></menu>"
" </menubar>"
" <toolbar name='Toolbar'>"
"  <toolitem action='Back'/><toolitem action='Forward'/><toolitem action='Up'/>"
"  <toolitem action='Home'/><toolitem action='Reload'/><toolitem action='ShowHidden'/>"
"  <placeholder name='LocationHere'/>"
"  <toolitem action='NewTab'/>"
" </toolbar>"
"</ui>";

/* ---- barra de ubicación --------------------------------------------- */

static void
on_location_activate(GtkEntry *e, CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    GFile   *f = parse_location(gtk_entry_get_text(e), t ? t->dir : NULL);

    if (!f)
        return;
    if (g_file_query_file_type(f, G_FILE_QUERY_INFO_NONE, NULL) == G_FILE_TYPE_REGULAR) {
        /* escribir la ruta de un archivo: va a su carpeta y lo marca */
        GFile *parent = g_file_get_parent(f);
        if (parent && t) {
            tab_go(t, parent, TRUE);
            g_free(t->select_after);
            t->select_after = g_file_get_basename(f);
        }
        if (parent)
            g_object_unref(parent);
    } else {
        crow_window_go(w, f, FALSE);
    }
    g_object_unref(f);
    if (t)
        tab_focus(t);
}

static gboolean
on_location_key(GtkWidget *e, GdkEventKey *ev, CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    if (ev->keyval == GDK_Escape && t) {
        char *p = display_path(t->dir);
        gtk_entry_set_text(GTK_ENTRY(e), p);
        g_free(p);
        tab_focus(t);
        return TRUE;
    }
    return FALSE;
}

/* ---- teclado -------------------------------------------------------- */

static gboolean
on_key_press(GtkWidget *win, GdkEventKey *ev, CrowWindow *w)
{
    GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(win));
    guint      mods = ev->state & gtk_accelerator_get_default_mod_mask();
    CrowTab   *t = crow_window_current_tab(w);

    /* en la terminal, las teclas son de la terminal (salvo F4) */
    if (term_key(w, ev))
        return TRUE;
    if (ev->keyval == GDK_F4 && mods == 0) {
        term_toggle(w);
        return TRUE;
    }
    /* en la barra de ubicación, Supr, F2 o Inicio son del texto, no de
     * los archivos: primero se le ofrece la tecla a la entrada */
    if (GTK_IS_ENTRY(focus))
        return gtk_window_propagate_key_event(GTK_WINDOW(win), ev);
    /* en el panel lateral, Supr, F2 o Enter son del panel (quitar un
     * marcador, renombrarlo), nunca de los archivos de la pestaña */
    if (focus && focus == places_view(w)) {
        if (gtk_window_propagate_key_event(GTK_WINDOW(win), ev))
            return TRUE;
        /* lo que el panel no usa tampoco va a los archivos: con el foco en
         * el panel, Supr nunca manda nada a la papelera */
        if (ev->keyval == GDK_Delete || ev->keyval == GDK_KP_Delete || ev->keyval == GDK_F2 ||
            (mods == GDK_MOD1_MASK && ev->keyval == GDK_Return))
            return TRUE;
    }
    /* Supr y Mayús+Supr, también los del teclado numérico: papelera o
     * borrar del todo (algunos teclados mandan KP_Delete) */
    if ((ev->keyval == GDK_Delete || ev->keyval == GDK_KP_Delete) &&
        (mods == 0 || mods == GDK_SHIFT_MASK) && t && !GTK_IS_ENTRY(focus)) {
        gtk_action_activate(act(w, mods ? "Delete" : "Trash"));
        return TRUE;
    }
    /* Esc detiene una búsqueda en marcha (queda lo encontrado) */
    if (ev->keyval == GDK_Escape && mods == 0 && t && t->find && t->loading) {
        tab_find_stop(t);
        return TRUE;
    }
    /* Retroceso sube de carpeta, como en ROX-Filer y Thunar */
    if (ev->keyval == GDK_BackSpace && mods == 0 && t) {
        tab_up(t);
        return TRUE;
    }
    /* Ctrl+= y el + del teclado numérico también agrandan */
    if (mods == GDK_CONTROL_MASK &&
        (ev->keyval == GDK_equal || ev->keyval == GDK_KP_Add)) {
        zoom_step(w, +1);
        return TRUE;
    }
    if (mods == GDK_CONTROL_MASK && ev->keyval == GDK_KP_Subtract) {
        zoom_step(w, -1);
        return TRUE;
    }
    /* Ctrl+Tab / Ctrl+Shift+Tab entre pestañas */
    if ((mods & GDK_CONTROL_MASK) && (ev->keyval == GDK_Tab || ev->keyval == GDK_ISO_Left_Tab)) {
        if (mods & GDK_SHIFT_MASK)
            a_prev_tab(NULL, w);
        else
            a_next_tab(NULL, w);
        return TRUE;
    }
    /* Alt+1…9: ir a esa pestaña */
    if (mods == GDK_MOD1_MASK && ev->keyval >= GDK_1 && ev->keyval <= GDK_9) {
        int n = ev->keyval - GDK_1;
        if (n < gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->notebook)))
            gtk_notebook_set_current_page(GTK_NOTEBOOK(w->notebook), n);
        return TRUE;
    }
    return FALSE;
}

/* botones 8 y 9 del mouse: atrás y adelante */
static gboolean
on_button_press(GtkWidget *win, GdkEventButton *ev, CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    if (!t || ev->type != GDK_BUTTON_PRESS)
        return FALSE;
    if (ev->button == 8) {
        tab_back(t);
        return TRUE;
    }
    if (ev->button == 9) {
        tab_forward(t);
        return TRUE;
    }
    return FALSE;
}

/* ---- filtrar la carpeta (Ctrl+F) -------------------------------------- */

static void
on_filter_changed(GtkEditable *e, CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    if (t && !w->syncing)
        tab_set_filter(t, gtk_entry_get_text(GTK_ENTRY(e)));
}

static void
filter_close(CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    w->syncing = TRUE;
    gtk_entry_set_text(GTK_ENTRY(w->filter_entry), "");
    w->syncing = FALSE;
    if (t) {
        tab_set_filter(t, NULL);
        tab_focus(t);
    }
    gtk_widget_hide(w->filterbar);
}

static gboolean
on_filter_key(GtkWidget *e, GdkEventKey *ev, CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    if (ev->keyval == GDK_Escape) {
        filter_close(w);
        return TRUE;
    }
    /* Enter o flecha abajo: a los archivos, con el filtro puesto */
    if ((ev->keyval == GDK_Return || ev->keyval == GDK_KP_Enter || ev->keyval == GDK_Down) && t) {
        tab_focus(t);
        return TRUE;
    }
    return FALSE;
}

static void
on_filter_close_clicked(GtkButton *b, CrowWindow *w)
{
    filter_close(w);
}

static GtkWidget *
filter_bar_new(CrowWindow *w)
{
    GtkWidget *hb = gtk_hbox_new(FALSE, 6), *lbl, *close;
    gtk_container_set_border_width(GTK_CONTAINER(hb), 3);
    lbl = gtk_label_new_with_mnemonic(_("_Filter:"));
    w->filter_entry = gtk_entry_new();
    gtk_widget_set_tooltip_text(w->filter_entry,
        _("Shows only the names that contain this text. Esc removes the filter."));
    gtk_label_set_mnemonic_widget(GTK_LABEL(lbl), w->filter_entry);
    g_signal_connect(w->filter_entry, "changed", G_CALLBACK(on_filter_changed), w);
    g_signal_connect(w->filter_entry, "key-press-event", G_CALLBACK(on_filter_key), w);
    close = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(close), GTK_RELIEF_NONE);
    gtk_button_set_image(GTK_BUTTON(close), gtk_image_new_from_stock(GTK_STOCK_CLOSE, GTK_ICON_SIZE_MENU));
    gtk_widget_set_tooltip_text(close, _("Remove the filter (Esc)"));
    g_signal_connect(close, "clicked", G_CALLBACK(on_filter_close_clicked), w);
    gtk_box_pack_start(GTK_BOX(hb), lbl, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(hb), w->filter_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hb), close, FALSE, FALSE, 0);
    return hb;
}

/* La barra muestra el filtro de la pestaña actual (cada una tiene el suyo). */
static void
filter_sync(CrowWindow *w, CrowTab *t)
{
    const char *cur;
    if (!w->filterbar)
        return;
    cur = gtk_entry_get_text(GTK_ENTRY(w->filter_entry));
    if (t && t->filter_raw) {
        if (strcmp(cur, t->filter_raw)) {
            w->syncing = TRUE;
            gtk_entry_set_text(GTK_ENTRY(w->filter_entry), t->filter_raw);
            w->syncing = FALSE;
        }
        gtk_widget_show(w->filterbar);
    } else if (!gtk_widget_has_focus(w->filter_entry)) {
        w->syncing = TRUE;
        gtk_entry_set_text(GTK_ENTRY(w->filter_entry), "");
        w->syncing = FALSE;
        gtk_widget_hide(w->filterbar);
    }
}

static void a_filter(GtkAction *a, CrowWindow *w)
{
    gtk_widget_show(w->filterbar);
    gtk_widget_grab_focus(w->filter_entry);
    gtk_editable_select_region(GTK_EDITABLE(w->filter_entry), 0, -1);
}

static void a_search(GtkAction *a, CrowWindow *w)
{
    find_dialog(w);
}

/* desde una búsqueda: la carpeta del resultado, en una pestaña nueva y
 * con el resultado marcado */
static void a_open_container(GtkAction *a, CrowWindow *w)
{
    GList      *files, *l;
    GHashTable *seen;
    int         opened = 0;
    CUR(w);

    if (!t->find)
        return;
    files = tab_selected_files(t);
    seen = g_hash_table_new_full(g_file_hash, (GEqualFunc)g_file_equal, g_object_unref, NULL);
    /* una pestaña por carpeta (como mucho 10), con lo elegido marcado */
    for (l = files; l && opened < 10; l = l->next) {
        GFile *parent = g_file_get_parent(l->data);
        if (parent && !g_hash_table_lookup(seen, parent)) {
            CrowTab *nt = crow_window_add_tab(w, parent, opened == 0);
            g_free(nt->select_after);
            nt->select_after = g_file_get_basename(l->data);
            g_hash_table_insert(seen, parent, GINT_TO_POINTER(1));
            opened++;
        } else if (parent) {
            g_object_unref(parent);
        }
    }
    g_hash_table_destroy(seen);
    g_list_free_full(files, g_object_unref);
}

static void a_shortcuts(GtkAction *a, CrowWindow *w)
{
    shortcuts_show(w);
}

/* ---- crear y cerrar ------------------------------------------------- */

static gboolean
show_term_idle(gpointer data)
{
    CrowWindow *w = data;
    CrowTab    *t = crow_window_current_tab(w);
    term_set_visible(w, TRUE);
    if (t)
        tab_focus(t);   /* al arrancar, el foco en los archivos */
    return FALSE;
}

static gboolean
on_first_map(GtkWidget *win, GdkEvent *ev, CrowWindow *w)
{
    g_signal_handlers_disconnect_by_func(win, on_first_map, w);
    g_timeout_add(150, show_term_idle, w);
    return FALSE;
}

static gboolean
on_configure(GtkWidget *win, GdkEventConfigure *ev, CrowWindow *w)
{
    if (!prefs.maximized) {
        prefs.win_w = ev->width;
        prefs.win_h = ev->height;
    }
    return FALSE;
}

static gboolean
on_window_state(GtkWidget *win, GdkEventWindowState *ev, CrowWindow *w)
{
    prefs.maximized = (ev->new_window_state & GDK_WINDOW_STATE_MAXIMIZED) != 0;
    return FALSE;
}

static void
on_destroy(GtkWidget *win, CrowWindow *w)
{
    GtkNotebook *nb = GTK_NOTEBOOK(w->notebook);

    if (prefs.sidebar)
        prefs.sidebar_width = gtk_paned_get_position(GTK_PANED(w->paned));
    if (w->term_box && gtk_widget_get_visible(w->term_box))
        prefs.terminal_height = MAX(60, w->term_box->allocation.height);
    term_destroy(w);
    prefs_save();

    if (w->status_idle)
        g_source_remove(w->status_idle);
    if (w->free_cancel) {
        g_cancellable_cancel(w->free_cancel);
        g_object_unref(w->free_cancel);
    }
    while (gtk_notebook_get_n_pages(nb) > 0) {
        CrowTab *t = tab_of_page(gtk_notebook_get_nth_page(nb, 0));
        gtk_notebook_remove_page(nb, 0);
        tab_free(t);
    }
    g_object_unref(w->ui);
    g_object_set_data(G_OBJECT(win), "crow-window", NULL);
    windows = g_list_remove(windows, w);
    if (w->flash_id)
        g_source_remove(w->flash_id);
    g_free(w->flash);
    g_free(w);   /* lo último: antes se liberaba y después se leía flash_id */
    /* si quedan copias en marcha, el programa espera a que terminen */
    if (--n_windows == 0 && !jobs_running())
        gtk_main_quit();
}

CrowWindow *
crow_window_new(void)
{
    CrowWindow *w = g_new0(CrowWindow, 1);
    GtkWidget  *vbox, *status, *frame, *loc_item, *zl;
    GtkToolItem *sep;
    GError     *err = NULL;
    int         i;

    n_windows++;
    windows = g_list_append(windows, w);
    w->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    g_object_set_data(G_OBJECT(w->win), "crow-window", w);
    gtk_window_set_default_size(GTK_WINDOW(w->win), prefs.win_w, prefs.win_h);
    gtk_window_set_role(GTK_WINDOW(w->win), "crowfiler-main");
    if (prefs.maximized)
        gtk_window_maximize(GTK_WINDOW(w->win));

    /* menú y barra con GtkUIManager */
    w->actions = gtk_action_group_new("crowfiler");
    gtk_action_group_set_translation_domain(w->actions, GETTEXT_PACKAGE);
    gtk_action_group_add_actions(w->actions, entries, G_N_ELEMENTS(entries), w);
    gtk_action_group_add_toggle_actions(w->actions, toggles, G_N_ELEMENTS(toggles), w);
    gtk_action_group_add_radio_actions(w->actions, view_entries, G_N_ELEMENTS(view_entries),
                                       prefs.view, G_CALLBACK(a_view), w);
    gtk_action_group_add_radio_actions(w->actions, sort_entries, G_N_ELEMENTS(sort_entries),
                                       prefs.sort, G_CALLBACK(a_sort), w);
    gtk_action_group_add_radio_actions(w->actions, density_entries, G_N_ELEMENTS(density_entries),
                                       CLAMP(prefs.density, 0, 2), G_CALLBACK(a_density), w);
    g_object_set(act(w, "Back"), "is-important", TRUE, NULL);
    g_object_set(act(w, "NewTab"), "short-label", _("Tab"), NULL);
    /* en la barra normal el nombre va abajo del ícono: corto */
    g_object_set(act(w, "Home"), "short-label", _("Personal"), NULL);
    gtk_action_set_icon_name(act(w, "NewTab"), "tab-new");
    gtk_action_set_icon_name(act(w, "Compress"), "package-x-generic");
    {   /* botón de archivos ocultos: el ícono que tenga el tema (si no, solo el texto) */
        static const char *eyes[] = { "view-hidden", "view-reveal", "stock_show-hidden",
                                      "view-visible", "eye", NULL };
        GtkIconTheme *th = gtk_icon_theme_get_default();
        for (i = 0; eyes[i]; i++)
            if (gtk_icon_theme_has_icon(th, eyes[i])) {
                gtk_action_set_icon_name(act(w, "ShowHidden"), eyes[i]);
                break;
            }
        g_object_set(act(w, "ShowHidden"), "is-important", TRUE, "short-label", _("Hidden"), NULL);
    }
    if (archive_manager_name()) {   /* "Abrir con Xarchiver", con el nombre del que haya */
        char *l = g_strdup_printf(_("Open with %s"), archive_manager_name());
        gtk_action_set_label(act(w, "OpenArchiver"), l);
        g_free(l);
    } else {
        gtk_action_set_visible(act(w, "OpenArchiver"), FALSE);
    }

    w->ui = gtk_ui_manager_new();
    gtk_ui_manager_insert_action_group(w->ui, w->actions, 0);
    if (!gtk_ui_manager_add_ui_from_string(w->ui, ui_xml, -1, &err)) {
        g_warning("UI: %s", err->message);
        g_error_free(err);
    }
    gtk_window_add_accel_group(GTK_WINDOW(w->win), gtk_ui_manager_get_accel_group(w->ui));
    w->menubar = gtk_ui_manager_get_widget(w->ui, "/Menu");
    w->toolbar = gtk_ui_manager_get_widget(w->ui, "/Toolbar");

    /* barra de ubicación dentro de la barra de herramientas */
    w->location = gtk_entry_new();
    gtk_widget_set_tooltip_text(w->location,
        _("Type a folder and press Enter (~ is your home folder)"));
    g_signal_connect(w->location, "activate", G_CALLBACK(on_location_activate), w);
    g_signal_connect(w->location, "key-press-event", G_CALLBACK(on_location_key), w);
    loc_item = GTK_WIDGET(gtk_tool_item_new());
    gtk_tool_item_set_expand(GTK_TOOL_ITEM(loc_item), TRUE);
    gtk_container_set_border_width(GTK_CONTAINER(loc_item), 2);
    gtk_container_add(GTK_CONTAINER(loc_item), w->location);
    sep = gtk_separator_tool_item_new();
    for (i = 0; i < gtk_toolbar_get_n_items(GTK_TOOLBAR(w->toolbar)); i++)
        if (gtk_toolbar_get_nth_item(GTK_TOOLBAR(w->toolbar), i) ==
            GTK_TOOL_ITEM(gtk_ui_manager_get_widget(w->ui, "/Toolbar/NewTab")))
            break;
    gtk_toolbar_insert(GTK_TOOLBAR(w->toolbar), sep, i);
    gtk_toolbar_insert(GTK_TOOLBAR(w->toolbar), GTK_TOOL_ITEM(loc_item), i + 1);
    tbstyle_add(w->toolbar);   /* normal o compacta (Ctrl+Alt+H) */
    tbstyle_watch(act(w, "ToolbarCompact"));

    /* pestañas */
    w->notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(w->notebook), TRUE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(w->notebook), FALSE);
    gtk_notebook_popup_enable(GTK_NOTEBOOK(w->notebook));
    g_signal_connect_after(w->notebook, "switch-page", G_CALLBACK(on_switch_page_after), w);

    /* panel lateral | pestañas */
    w->paned = gtk_hpaned_new();
    w->sidebar = places_new(w);
    gtk_paned_pack1(GTK_PANED(w->paned), w->sidebar, FALSE, FALSE);
    {
        GtkWidget *right = gtk_vbox_new(FALSE, 0);
        w->filterbar = filter_bar_new(w);
        gtk_box_pack_start(GTK_BOX(right), w->filterbar, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(right), w->notebook, TRUE, TRUE, 0);
        /* pestañas arriba, terminal abajo (F4) */
        w->vpaned = gtk_vpaned_new();
        w->term_box = gtk_vbox_new(FALSE, 0);
        gtk_paned_pack1(GTK_PANED(w->vpaned), right, TRUE, FALSE);
        gtk_paned_pack2(GTK_PANED(w->vpaned), w->term_box, FALSE, TRUE);
        gtk_paned_pack2(GTK_PANED(w->paned), w->vpaned, TRUE, TRUE);
    }
    gtk_paned_set_position(GTK_PANED(w->paned), prefs.sidebar_width);

    /* barra de estado: elementos | selección | espacio libre | tamaño */
    status = gtk_hbox_new(FALSE, 12);
    gtk_container_set_border_width(GTK_CONTAINER(status), 2);
    w->st_items = gtk_label_new("");
    w->st_sel = gtk_label_new("");
    w->st_free = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(w->st_items), 0, 0.5);
    gtk_misc_set_alignment(GTK_MISC(w->st_sel), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(w->st_sel), PANGO_ELLIPSIZE_END);   /* si no entra, se corta el tipo */
    gtk_box_pack_start(GTK_BOX(status), w->st_items, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(status), w->st_sel, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(status), w->st_free, FALSE, FALSE, 0);
    zl = gtk_image_new_from_stock(GTK_STOCK_ZOOM_IN, GTK_ICON_SIZE_MENU);
    w->zoom = gtk_hscale_new_with_range(0, G_N_ELEMENTS(zoom_steps) - 1, 1);
    gtk_scale_set_draw_value(GTK_SCALE(w->zoom), FALSE);
    gtk_range_set_increments(GTK_RANGE(w->zoom), 1, 1);
    gtk_widget_set_size_request(w->zoom, 110, -1);
    gtk_widget_set_tooltip_text(w->zoom, _("Icon size"));
    g_signal_connect(w->zoom, "format-value", G_CALLBACK(zoom_format), NULL);
    g_signal_connect(w->zoom, "value-changed", G_CALLBACK(on_zoom_changed), w);
    gtk_box_pack_end(GTK_BOX(status), w->zoom, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(status), zl, FALSE, FALSE, 0);
    frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(frame), status);

    vbox = gtk_vbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), w->menubar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), w->toolbar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), w->paned, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), frame, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w->win), vbox);
    gtk_widget_show_all(vbox);
    gtk_widget_set_visible(w->sidebar, prefs.sidebar);
    gtk_widget_hide(w->term_box);
    gtk_widget_hide(w->filterbar);
    if (prefs.terminal)   /* estaba abierta al salir: vuelve, ya con la ventana armada */
        g_signal_connect(w->win, "map-event", G_CALLBACK(on_first_map), w);

    g_signal_connect(w->win, "key-press-event", G_CALLBACK(on_key_press), w);
    term_window_setup(w);
    g_signal_connect(w->win, "button-press-event", G_CALLBACK(on_button_press), w);
    g_signal_connect(w->win, "configure-event", G_CALLBACK(on_configure), w);
    g_signal_connect(w->win, "window-state-event", G_CALLBACK(on_window_state), w);
    g_signal_connect(w->win, "destroy", G_CALLBACK(on_destroy), w);

    sync_view_controls(w);
    crow_window_update_actions(w);
    return w;
}
