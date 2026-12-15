/* clip.c - portapapeles (copiar, cortar, pegar) y arrastrar y soltar
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * El portapapeles usa el mismo formato que Thunar, PCManFM y Nautilus
 * (x-special/gnome-copied-files), así se puede copiar en uno y pegar en
 * otro. También ofrece text/uri-list y las rutas como texto, para pegarlas
 * en una terminal o un editor.
 */
#include <string.h>
#include "crowfiler.h"

enum { T_GNOME, T_URIS, T_TEXT };

static GList   *clip_files;   /* GFile* */
static gboolean clip_cut;

static void
clip_get(GtkClipboard *cb, GtkSelectionData *sd, guint info, gpointer data)
{
    GString *s = g_string_new(NULL);
    GList   *l;

    if (info == T_URIS) {
        char **uris = g_new0(char *, g_list_length(clip_files) + 1);
        int    i = 0;
        for (l = clip_files; l; l = l->next)
            uris[i++] = g_file_get_uri(l->data);
        gtk_selection_data_set_uris(sd, uris);
        g_strfreev(uris);
        g_string_free(s, TRUE);
        return;
    }
    if (info == T_GNOME)
        g_string_append(s, clip_cut ? "cut" : "copy");
    for (l = clip_files; l; l = l->next) {
        char *x = info == T_GNOME ? g_file_get_uri(l->data) : g_file_get_parse_name(l->data);
        if (s->len)
            g_string_append_c(s, '\n');
        g_string_append(s, x);
        g_free(x);
    }
    if (info == T_GNOME)
        gtk_selection_data_set(sd, gtk_selection_data_get_target(sd), 8, (guchar *)s->str, s->len);
    else
        gtk_selection_data_set_text(sd, s->str, s->len);
    g_string_free(s, TRUE);
}

static void
clip_clear(GtkClipboard *cb, gpointer data)
{
    g_list_free_full(clip_files, g_object_unref);
    clip_files = NULL;
}

void
clip_set(GList *files, gboolean cut)
{
    static const GtkTargetEntry targets[] = {
        { "x-special/gnome-copied-files", 0, T_GNOME },
        { "text/uri-list", 0, T_URIS },
        { "UTF8_STRING", 0, T_TEXT },
        { "text/plain;charset=utf-8", 0, T_TEXT },
        { "text/plain", 0, T_TEXT },
    };
    GtkClipboard *cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    GList        *copy = NULL, *l;

    for (l = files; l; l = l->next)
        copy = g_list_append(copy, g_object_ref(l->data));
    /* set_with_data llama primero a clip_clear con lo anterior */
    if (gtk_clipboard_set_with_data(cb, targets, G_N_ELEMENTS(targets), clip_get, clip_clear, NULL)) {
        clip_files = copy;
        clip_cut = cut;
    } else {
        g_list_free_full(copy, g_object_unref);
    }
}

GList *
uris_to_files(const char *const *uris)
{
    GList *res = NULL;
    int    i;

    for (i = 0; uris && uris[i]; i++)
        if (*uris[i])
            res = g_list_append(res, g_file_new_for_uri(uris[i]));
    return res;
}

typedef struct {
    CrowWindow *w;
    GtkWidget  *win;     /* referencia, por si la ventana se cierra antes */
    GFile      *dest;
} Paste;

static void
paste_free(Paste *p)
{
    g_object_unref(p->win);
    g_object_unref(p->dest);
    g_free(p);
}

static void
paste_files(Paste *p, GList *files, gboolean cut)
{
    if (files && gtk_widget_get_visible(p->win))
        job_start(GTK_WINDOW(p->win), cut ? JOB_MOVE : JOB_COPY, files, p->dest);
    /* lo cortado se pega una sola vez */
    if (cut)
        gtk_clipboard_clear(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
}

static void
got_uris(GtkClipboard *cb, char **uris, gpointer data)
{
    Paste *p = data;
    GList *files = uris_to_files((const char *const *)uris);
    paste_files(p, files, FALSE);
    g_list_free_full(files, g_object_unref);
    paste_free(p);
}

static void
got_gnome(GtkClipboard *cb, GtkSelectionData *sd, gpointer data)
{
    Paste *p = data;
    int    len = sd ? gtk_selection_data_get_length(sd) : -1;

    if (len > 0) {
        char    *text = g_strndup((const char *)gtk_selection_data_get_data(sd), len);
        char   **lines = g_strsplit(text, "\n", -1);
        gboolean cut = lines[0] && g_str_equal(g_strstrip(lines[0]), "cut");
        GList   *files = NULL;
        int      i;
        for (i = 1; lines[i]; i++) {
            char *u = g_strstrip(lines[i]);
            if (*u)
                files = g_list_append(files, g_file_new_for_uri(u));
        }
        paste_files(p, files, cut);
        g_list_free_full(files, g_object_unref);
        g_strfreev(lines);
        g_free(text);
        paste_free(p);
        return;
    }
    /* otro programa que solo ofrece una lista de URI: se copia */
    gtk_clipboard_request_uris(cb, got_uris, p);
}

void
clip_paste(CrowWindow *w, GFile *dest)
{
    Paste *p = g_new0(Paste, 1);

    p->w = w;
    p->win = g_object_ref(w->win);
    p->dest = g_object_ref(dest);
    gtk_clipboard_request_contents(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                                   gdk_atom_intern_static_string("x-special/gnome-copied-files"),
                                   got_gnome, p);
}

/* ---- arrastrar y soltar ----------------------------------------------- */

static const GtkTargetEntry dnd_targets[] = {
    { "text/uri-list", 0, 0 },
};

/* La carpeta bajo el puntero (o la de la pestaña). *path queda con la
 * fila de esa carpeta, para resaltarla, o NULL. */
static GFile *
drop_dir_at(CrowTab *t, GtkWidget *view, int x, int y, GtkTreePath **path)
{
    GtkTreePath *p = NULL;
    GtkTreeIter  it;
    int          bx, by;

    *path = NULL;
    if (EXO_IS_ICON_VIEW(view)) {
        p = exo_icon_view_get_path_at_pos(EXO_ICON_VIEW(view), x, y);   /* coordenadas del widget */
    } else {
        gtk_tree_view_convert_widget_to_bin_window_coords(GTK_TREE_VIEW(view), x, y, &bx, &by);
        if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(view), bx, by, &p, NULL, NULL, NULL))
            p = NULL;
    }
    if (p && gtk_tree_model_get_iter(t->filter, &it, p)) {
        gboolean dir;
        char    *name;
        gtk_tree_model_get(t->filter, &it, COL_IS_DIR, &dir, COL_FILENAME, &name, -1);
        if (dir) {
            GFile *f = g_file_get_child(t->dir, name);
            g_free(name);
            *path = p;
            return f;
        }
        g_free(name);
    }
    if (p)
        gtk_tree_path_free(p);
    return g_object_ref(t->dir);
}

static void
highlight(GtkWidget *view, GtkTreePath *p)
{
    if (EXO_IS_ICON_VIEW(view))
        exo_icon_view_set_drag_dest_item(EXO_ICON_VIEW(view), p, EXO_ICON_VIEW_DROP_INTO);
    else
        gtk_tree_view_set_drag_dest_row(GTK_TREE_VIEW(view), p, GTK_TREE_VIEW_DROP_INTO_OR_AFTER);
}

/* Lo que se arrastra sale de esta misma vista */
static gboolean
from_here(GdkDragContext *ctx, GtkWidget *view)
{
    return gtk_drag_get_source_widget(ctx) == view;
}

/* ---- desplazarse solo al arrastrar cerca del borde ------------------- */

#define EDGE 36   /* píxeles junto al borde donde la vista se desplaza */

/* Cuánto desplazar según qué tan cerca del borde está el puntero: más
 * rápido cuanto más cerca; 0 si está lejos. */
static double
edge_step(int pos, int size)
{
    if (pos < EDGE)
        return -(2 + (EDGE - MAX(pos, 0)) * 0.6);
    if (pos > size - EDGE)
        return 2 + (MIN(pos, size) - (size - EDGE)) * 0.6;
    return 0;
}

static gboolean
autoscroll_tick(gpointer data)
{
    GtkWidget     *view = data;
    CrowTab       *t = g_object_get_data(G_OBJECT(view), "crow-tab");
    GtkAllocation  a;
    int            x, y;
    double         dy, dx;
    GtkAdjustment *adj;

    gtk_widget_get_pointer(view, &x, &y);
    gtk_widget_get_allocation(view, &a);
    /* compacta: las columnas van de costado, se desplaza en horizontal */
    if (t->mode == VIEW_COMPACT) {
        adj = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(t->scroll));
        dx = edge_step(x, a.width);
        dy = dx;
    } else {
        adj = t->vadj;
        dy = edge_step(y, a.height);
    }
    if (dy == 0 || x < 0 || y < 0 || x > a.width || y > a.height) {
        g_object_set_data(G_OBJECT(view), "crow-autoscroll", NULL);
        return FALSE;
    }
    gtk_adjustment_set_value(adj, CLAMP(gtk_adjustment_get_value(adj) + dy,
                                        gtk_adjustment_get_lower(adj),
                                        gtk_adjustment_get_upper(adj) - gtk_adjustment_get_page_size(adj)));
    return TRUE;
}

static void
autoscroll_stop(gpointer id)
{
    g_source_remove(GPOINTER_TO_UINT(id));
}

/* Al arrastrar archivos hasta el borde de arriba o de abajo, la vista se
 * desplaza para llegar a las carpetas que no se ven. */
static void
autoscroll_check(GtkWidget *view, CrowTab *t, int x, int y)
{
    GtkAllocation a;
    gboolean      near;

    gtk_widget_get_allocation(view, &a);
    near = t->mode == VIEW_COMPACT ? edge_step(x, a.width) != 0 : edge_step(y, a.height) != 0;
    if (near && !g_object_get_data(G_OBJECT(view), "crow-autoscroll"))
        g_object_set_data_full(G_OBJECT(view), "crow-autoscroll",
                               GUINT_TO_POINTER(g_timeout_add(30, autoscroll_tick, view)),
                               autoscroll_stop);
}

static gboolean
on_drag_motion(GtkWidget *view, GdkDragContext *ctx, int x, int y, guint time, CrowTab *t)
{
    GtkTreePath    *p;
    GFile          *dest = drop_dir_at(t, view, x, y, &p);
    GdkModifierType mods;
    GdkDragAction   act;

    autoscroll_check(view, t, x, y);
    gdk_window_get_pointer(gtk_widget_get_window(view), NULL, NULL, &mods);
    /* soltar sobre la carpeta de la pestaña lo que salió de ella: nada */
    if (from_here(ctx, view) && g_file_equal(dest, t->dir)) {
        highlight(view, NULL);
        gdk_drag_status(ctx, 0, time);
        g_object_unref(dest);
        return TRUE;
    }
    /* soltar una carpeta sobre sí misma: nada */
    if (p && from_here(ctx, view)) {
        gboolean sel = EXO_IS_ICON_VIEW(view)
            ? exo_icon_view_path_is_selected(EXO_ICON_VIEW(view), p)
            : gtk_tree_selection_path_is_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(view)), p);
        if (sel) {
            highlight(view, NULL);
            gdk_drag_status(ctx, 0, time);
            gtk_tree_path_free(p);
            g_object_unref(dest);
            return TRUE;
        }
    }
    highlight(view, p);
    if (mods & GDK_CONTROL_MASK)
        act = GDK_ACTION_COPY;
    else if (mods & GDK_SHIFT_MASK)
        act = GDK_ACTION_MOVE;
    else   /* sin teclas: en el mismo disco se mueve, si no se copia (se decide al soltar) */
        act = from_here(ctx, view) || gtk_drag_get_source_widget(ctx) ? GDK_ACTION_MOVE : GDK_ACTION_COPY;
    g_object_set_data(G_OBJECT(view), "dnd-auto",
                      GINT_TO_POINTER(!(mods & (GDK_CONTROL_MASK | GDK_SHIFT_MASK))));
    gdk_drag_status(ctx, act & gdk_drag_context_get_actions(ctx) ? act : GDK_ACTION_COPY, time);
    if (p)
        gtk_tree_path_free(p);
    g_object_unref(dest);
    return TRUE;
}

static void
on_drag_leave(GtkWidget *view, GdkDragContext *ctx, guint time, CrowTab *t)
{
    g_object_set_data(G_OBJECT(view), "crow-autoscroll", NULL);
    highlight(view, NULL);
}

static gboolean
on_drag_drop(GtkWidget *view, GdkDragContext *ctx, int x, int y, guint time, CrowTab *t)
{
    gtk_drag_get_data(view, ctx, gdk_atom_intern_static_string("text/uri-list"), time);
    return TRUE;
}

static gboolean
same_filesystem(GFile *a, GFile *b)
{
    GFileInfo *ia = g_file_query_info(a, G_FILE_ATTRIBUTE_ID_FILESYSTEM, 0, NULL, NULL);
    GFileInfo *ib = g_file_query_info(b, G_FILE_ATTRIBUTE_ID_FILESYSTEM, 0, NULL, NULL);
    gboolean   same = ia && ib &&
        g_strcmp0(g_file_info_get_attribute_string(ia, G_FILE_ATTRIBUTE_ID_FILESYSTEM),
                  g_file_info_get_attribute_string(ib, G_FILE_ATTRIBUTE_ID_FILESYSTEM)) == 0;
    if (ia)
        g_object_unref(ia);
    if (ib)
        g_object_unref(ib);
    return same;
}

/* Antes de mover con un arrastre: un arrastre sin querer puede mandar
 * algo adentro de otra carpeta y después no se sabe adónde fue. Devuelve
 * la acción elegida (mover, copiar) o 0 si se canceló. */
GdkDragAction
confirm_move(GtkWindow *parent, GList *files, GFile *dest)
{
    char      *where = g_file_get_parse_name(dest);
    char      *dname = g_file_get_basename(dest);
    char      *msg;
    GtkWidget *d;
    int        r;

    if (files && !files->next) {
        char *name = g_file_get_basename(files->data);
        msg = g_strdup_printf(_("Move “%s” into “%s”?"), name, dname);
        g_free(name);
    } else
        msg = g_strdup_printf(ngettext("Move %d item into “%s”?", "Move %d items into “%s”?",
                                       g_list_length(files)),
                              g_list_length(files), dname);
    d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                               GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", msg);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), _("Destination: %s"), where);
    gtk_window_set_title(GTK_WINDOW(d), _("Move"));
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           _("C_opy"), 1, _("_Move"), 2, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), 2);
    /* la ventana activa suele ser la de origen del arrastre: que la
     * pregunta quede al frente y con el teclado (Enter mueve, Esc cancela) */
    gtk_window_set_keep_above(GTK_WINDOW(d), TRUE);
    gtk_widget_show_all(d);
    gtk_window_present_with_time(GTK_WINDOW(d), gtk_get_current_event_time());
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    g_free(msg);
    g_free(dname);
    g_free(where);
    return r == 2 ? GDK_ACTION_MOVE : r == 1 ? GDK_ACTION_COPY : 0;
}

static void
on_drag_received(GtkWidget *view, GdkDragContext *ctx, int x, int y, GtkSelectionData *sd,
                 guint info, guint time, CrowTab *t)
{
    char       **uris = gtk_selection_data_get_uris(sd);
    GList       *files = uris_to_files((const char *const *)uris);
    GtkTreePath *p;
    GFile       *dest = drop_dir_at(t, view, x, y, &p);
    GdkDragAction act = gdk_drag_context_get_selected_action(ctx);
    gboolean     ok = files != NULL;

    g_signal_stop_emission_by_name(view, "drag-data-received");
    highlight(view, NULL);
    if (files && GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "dnd-auto")))
        act = same_filesystem(files->data, dest) ? GDK_ACTION_MOVE : GDK_ACTION_COPY;
    /* el movimiento lo hace CrowFiler: al origen no se le pide borrar. Se
     * termina el arrastre antes de preguntar, para no dejar colgado al
     * programa de donde vino */
    gtk_drag_finish(ctx, ok, FALSE, time);
    if (files && act == GDK_ACTION_MOVE)
        act = confirm_move(GTK_WINDOW(t->win->win), files, dest);
    if (files && act)
        job_start(GTK_WINDOW(t->win->win), act == GDK_ACTION_MOVE ? JOB_MOVE : JOB_COPY, files, dest);
    if (p)
        gtk_tree_path_free(p);
    g_object_unref(dest);
    g_list_free_full(files, g_object_unref);
    g_strfreev(uris);
}

/* ---- origen ---------------------------------------------------------- */

static void
on_drag_get(GtkWidget *view, GdkDragContext *ctx, GtkSelectionData *sd, guint info,
            guint time, CrowTab *t)
{
    GList *files = tab_selected_files(t), *l;
    char **uris = g_new0(char *, g_list_length(files) + 1);
    int    i = 0;

    for (l = files; l; l = l->next)
        uris[i++] = g_file_get_uri(l->data);
    gtk_selection_data_set_uris(sd, uris);
    g_strfreev(uris);
    g_list_free_full(files, g_object_unref);
}

/* ExoIconView y GtkTreeView querrían sacar la fila del modelo: no. */
static void
on_drag_delete(GtkWidget *view, GdkDragContext *ctx, CrowTab *t)
{
    g_signal_stop_emission_by_name(view, "drag-data-delete");
}

void
tab_setup_dnd(CrowTab *t, GtkWidget *view)
{
    GdkDragAction acts = GDK_ACTION_COPY | GDK_ACTION_MOVE | GDK_ACTION_LINK;

    if (EXO_IS_ICON_VIEW(view))
        exo_icon_view_enable_model_drag_source(EXO_ICON_VIEW(view), GDK_BUTTON1_MASK,
                                               dnd_targets, G_N_ELEMENTS(dnd_targets), acts);
    else
        gtk_tree_view_enable_model_drag_source(GTK_TREE_VIEW(view), GDK_BUTTON1_MASK,
                                               dnd_targets, G_N_ELEMENTS(dnd_targets), acts);
    gtk_drag_dest_set(view, 0, dnd_targets, G_N_ELEMENTS(dnd_targets),
                      GDK_ACTION_COPY | GDK_ACTION_MOVE);
    g_signal_connect_after(view, "drag-data-get", G_CALLBACK(on_drag_get), t);
    g_signal_connect(view, "drag-data-delete", G_CALLBACK(on_drag_delete), t);
    g_object_set_data(G_OBJECT(view), "crow-tab", t);
    g_signal_connect(view, "drag-motion", G_CALLBACK(on_drag_motion), t);
    g_signal_connect(view, "drag-leave", G_CALLBACK(on_drag_leave), t);
    g_signal_connect(view, "drag-drop", G_CALLBACK(on_drag_drop), t);
    g_signal_connect(view, "drag-data-received", G_CALLBACK(on_drag_received), t);
}
