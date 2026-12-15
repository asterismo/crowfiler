/* openwith.c - «Abrir con»: el submenú de aplicaciones y el diálogo para
 * elegir otra (GTK2 no trae GtkAppChooser)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * El diálogo viene del de PelicanMail (src/msgview.c, choose_app), con
 * dos agregados: un comando a mano y abrir varios archivos a la vez.
 */
#include <string.h>
#include "crowfiler.h"

enum { A_ICON, A_NAME, A_APP, A_N };

static gint
cmp_apps(gconstpointer a, gconstpointer b)
{
    return g_utf8_collate(g_app_info_get_name((GAppInfo *)a), g_app_info_get_name((GAppInfo *)b));
}

/* Aplicaciones para ese tipo, con la predeterminada primero. */
GList *
apps_for_type(const char *type)
{
    GList    *apps, *l;
    GAppInfo *def;

    if (!type)
        return NULL;
    apps = g_app_info_get_all_for_type(type);
    def = g_app_info_get_default_for_type(type, FALSE);
    if (def) {
        for (l = apps; l; l = l->next)
            if (g_app_info_equal(l->data, def))
                break;
        if (l) {
            apps = g_list_remove_link(apps, l);
            g_list_free_full(l, g_object_unref);
        }
        apps = g_list_prepend(apps, def);
    }
    return apps;
}

/* Las aplicaciones que sirven para todos esos tipos a la vez (p. ej. un
 * JPG, un PNG y un TIFF elegidos juntos: el GIMP, el visor de imágenes…),
 * con la predeterminada del primero adelante. */
GList *
apps_for_types(char **types)
{
    GList *apps, *l, *next;
    guint  i;

    if (!types || !types[0])
        return NULL;
    apps = apps_for_type(types[0]);
    for (i = 1; types[i] && apps; i++) {
        GList *other = g_app_info_get_all_for_type(types[i]);
        for (l = apps; l; l = next) {
            GList *o;
            next = l->next;
            for (o = other; o; o = o->next)
                if (g_app_info_equal(l->data, o->data))
                    break;
            if (!o) {
                g_object_unref(l->data);
                apps = g_list_delete_link(apps, l);
            }
        }
        g_list_free_full(other, g_object_unref);
    }
    return apps;
}

gboolean
launch_with(GtkWindow *parent, GAppInfo *app, GList *files)
{
    GdkAppLaunchContext *ctx = gdk_app_launch_context_new();
    GError              *err = NULL;
    GList               *one = NULL, *l;
    gboolean             ok = TRUE;

    gdk_app_launch_context_set_screen(ctx, gtk_widget_get_screen(GTK_WIDGET(parent)));
    gdk_app_launch_context_set_timestamp(ctx, gtk_get_current_event_time());
    if (g_app_info_supports_files(app) || g_app_info_supports_uris(app) || !files || !files->next) {
        ok = g_app_info_launch(app, files, G_APP_LAUNCH_CONTEXT(ctx), &err);
    } else {
        /* la aplicación abre de a un archivo: una vez por cada uno */
        for (l = files; l && ok; l = l->next) {
            one = g_list_prepend(NULL, l->data);
            ok = g_app_info_launch(app, one, G_APP_LAUNCH_CONTEXT(ctx), &err);
            g_list_free(one);
        }
    }
    if (!ok) {
        char *msg = g_strdup_printf(_("Could not start %s"), g_app_info_get_name(app));
        error_dialog(parent, msg, err->message);
        g_free(msg);
        g_error_free(err);
    }
    g_object_unref(ctx);
    return ok;
}

static void
on_row_activated(GtkTreeView *tv, GtkTreePath *p, GtkTreeViewColumn *c, GtkDialog *dlg)
{
    gtk_dialog_response(dlg, GTK_RESPONSE_ACCEPT);
}

static void
on_app_selected(GtkTreeSelection *sel, GtkEntry *cmd)
{
    GtkTreeModel *m;
    GtkTreeIter   it;
    GAppInfo     *app;

    if (gtk_tree_selection_get_selected(sel, &m, &it)) {
        gtk_tree_model_get(m, &it, A_APP, &app, -1);
        gtk_entry_set_text(cmd, g_app_info_get_commandline(app) ? g_app_info_get_commandline(app) : "");
        g_object_set_data(G_OBJECT(cmd), "from-list", GINT_TO_POINTER(1));
        g_object_unref(app);
    }
}

static void
on_cmd_changed(GtkEditable *e, GtkTreeView *tv)
{
    /* escribir un comando a mano deja de lado la fila elegida */
    if (!g_object_get_data(G_OBJECT(e), "from-list"))
        gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(tv));
    g_object_set_data(G_OBJECT(e), "from-list", NULL);
}

/* Diálogo para elegir la aplicación. Devuelve una referencia nueva o NULL;
 * *remember dice si hay que dejarla como predeterminada para ese tipo. */
static GAppInfo *choose_app_full(GtkWindow *parent, const char *what, const char *type,
                                 char **types, gboolean *remember);

GAppInfo *
choose_app(GtkWindow *parent, const char *what, const char *type, gboolean *remember)
{
    return choose_app_full(parent, what, type, NULL, remember);
}

/* Con varios tipos distintos (types), arriba van las que sirven para todos. */
static GAppInfo *
choose_app_full(GtkWindow *parent, const char *what, const char *type, char **types,
                gboolean *remember)
{
    GtkWidget    *dlg, *sw, *tv, *chk, *lbl, *area, *cmd, *hb, *cl;
    GtkListStore *store = gtk_list_store_new(A_N, G_TYPE_ICON, G_TYPE_STRING, G_TYPE_APP_INFO);
    GtkCellRenderer   *r;
    GtkTreeViewColumn *col;
    GList        *all = g_list_sort(g_app_info_get_all(), cmp_apps), *rec, *l;
    GAppInfo     *chosen = NULL;
    char         *msg, *desc = type ? g_content_type_get_description(type) : NULL;

    *remember = FALSE;
    /* las recomendadas para el tipo arriba, después todas las demás */
    rec = type ? apps_for_type(type) : apps_for_types(types);
    for (l = rec; l; l = l->next) {
        GtkTreeIter it;
        gtk_list_store_insert_with_values(store, &it, -1, A_ICON, g_app_info_get_icon(l->data),
                                          A_NAME, g_app_info_get_name(l->data), A_APP, l->data, -1);
    }
    for (l = all; l; l = l->next) {
        GAppInfo   *app = l->data;
        GtkTreeIter it;
        GList      *x;
        gboolean    dup = FALSE;
        if (!g_app_info_should_show(app))
            continue;
        for (x = rec; x && !dup; x = x->next)
            dup = g_app_info_equal(x->data, app);
        if (!dup)
            gtk_list_store_insert_with_values(store, &it, -1, A_ICON, g_app_info_get_icon(app),
                                              A_NAME, g_app_info_get_name(app), A_APP, app, -1);
    }
    g_list_free_full(all, g_object_unref);

    dlg = gtk_dialog_new_with_buttons(_("Open With"), parent, GTK_DIALOG_MODAL,
                                      GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                      GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 400, 460);
    area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 6);
    gtk_box_set_spacing(GTK_BOX(area), 6);

    msg = g_markup_printf_escaped(_("Choose the application to open <b>%s</b>\n<small>%s</small>"),
                                  what, desc ? desc : "");
    lbl = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(lbl), msg);
    gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_MIDDLE);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
    g_free(msg);
    gtk_box_pack_start(GTK_BOX(area), lbl, FALSE, FALSE, 0);

    tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tv), FALSE);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(tv), A_NAME);
    col = gtk_tree_view_column_new();
    r = gtk_cell_renderer_pixbuf_new();
    g_object_set(r, "stock-size", GTK_ICON_SIZE_LARGE_TOOLBAR, NULL);
    gtk_tree_view_column_pack_start(col, r, FALSE);
    gtk_tree_view_column_add_attribute(col, r, "gicon", A_ICON);
    r = gtk_cell_renderer_text_new();
    gtk_tree_view_column_pack_start(col, r, TRUE);
    gtk_tree_view_column_add_attribute(col, r, "text", A_NAME);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), col);
    g_signal_connect(tv, "row-activated", G_CALLBACK(on_row_activated), dlg);

    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_box_pack_start(GTK_BOX(area), sw, TRUE, TRUE, 0);

    /* comando a mano, por ejemplo "gimp" o "xterm -e less" */
    hb = gtk_hbox_new(FALSE, 6);
    cl = gtk_label_new_with_mnemonic(_("Co_mmand:"));
    cmd = gtk_entry_new();
    gtk_label_set_mnemonic_widget(GTK_LABEL(cl), cmd);
    gtk_entry_set_activates_default(GTK_ENTRY(cmd), TRUE);
    gtk_widget_set_tooltip_text(cmd, _("Or type a command; the file is added at the end"));
    gtk_box_pack_start(GTK_BOX(hb), cl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), cmd, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(area), hb, FALSE, FALSE, 0);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), "changed",
                     G_CALLBACK(on_app_selected), cmd);
    g_signal_connect(cmd, "changed", G_CALLBACK(on_cmd_changed), tv);

    msg = g_strdup_printf(_("_Always use it for “%s”"), desc ? desc : type ? type : "");
    chk = gtk_check_button_new_with_mnemonic(msg);
    g_free(msg);
    gtk_widget_set_sensitive(chk, type != NULL);
    gtk_box_pack_start(GTK_BOX(area), chk, FALSE, FALSE, 0);

    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(tv);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        GtkTreeModel *model;
        GtkTreeIter   it;
        char         *text = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(cmd))));

        if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)),
                                            &model, &it)) {
            gtk_tree_model_get(model, &it, A_APP, &chosen, -1);
        } else if (*text) {
            GError *err = NULL;
            chosen = g_app_info_create_from_commandline(text, NULL,
                         G_APP_INFO_CREATE_SUPPORTS_STARTUP_NOTIFICATION, &err);
            if (!chosen) {
                error_dialog(parent, _("That command can't be used"), err->message);
                g_error_free(err);
            }
        }
        *remember = chosen && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk));
        g_free(text);
    }
    gtk_widget_destroy(dlg);
    g_list_free_full(rec, g_object_unref);
    g_free(desc);
    return chosen;
}

/* «Abrir con» completo sobre una lista de archivos del mismo tipo. */
void
open_with_dialog(GtkWindow *parent, GList *files, const char *type, char **types)
{
    gboolean  remember;
    GAppInfo *app;
    char     *what;

    if (!files)
        return;
    if (files->next) {
        int n = g_list_length(files);
        what = g_strdup_printf(ngettext("%d file", "%d files", n), n);
    } else {
        char *b = g_file_get_basename(files->data);
        what = g_filename_display_name(b);
        g_free(b);
    }
    app = choose_app_full(parent, what, type, types, &remember);
    if (app) {
        if (remember && type) {
            GError *err = NULL;
            /* queda en ~/.config/mimeapps.list, como en Thunar o PelicanMail */
            if (!g_app_info_set_as_default_for_type(app, type, &err)) {
                error_dialog(parent, _("Could not save it as the default application"), err->message);
                g_error_free(err);
            }
        }
        launch_with(parent, app, files);
        g_object_unref(app);
    }
    g_free(what);
}
