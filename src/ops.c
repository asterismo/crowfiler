/* ops.c - renombrar, mandar a la papelera y crear carpetas
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Copiar, mover y borrar del todo, en segundo plano y con progreso,
 * llegan en la etapa 4 (src/ops.c crece ahí).
 */
#include <string.h>
#include "crowfiler.h"

/* Pide un nombre en un diálogo chico. Si select_stem, deja seleccionado
 * el nombre sin la extensión, como Thunar: "foto" de "foto.jpg". */
static char *
ask_name(GtkWindow *parent, const char *title, const char *prompt, const char *initial,
         gboolean select_stem, const char *ok_label)
{
    GtkWidget *d, *area, *lbl, *entry;
    char      *res = NULL;
    const char *dot;

    d = gtk_dialog_new_with_buttons(title, parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    ok_label, GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    gtk_window_set_default_size(GTK_WINDOW(d), 360, -1);
    area = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(area), 8);
    gtk_box_set_spacing(GTK_BOX(area), 6);
    lbl = gtk_label_new(prompt);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
    entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entry), initial);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_box_pack_start(GTK_BOX(area), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area), entry, FALSE, FALSE, 0);
    gtk_widget_show_all(d);

    dot = select_stem ? strrchr(initial, '.') : NULL;
    if (dot && dot != initial)
        gtk_editable_select_region(GTK_EDITABLE(entry), 0,
                                   g_utf8_pointer_to_offset(initial, dot));
    else
        gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);

    while (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        const char *t = gtk_entry_get_text(GTK_ENTRY(entry));
        if (!*t || g_str_equal(t, ".") || g_str_equal(t, "..")) {
            error_dialog(GTK_WINDOW(d), _("The name can't be empty"), NULL);
        } else if (strchr(t, '/')) {
            error_dialog(GTK_WINDOW(d), _("The name can't contain “/”"),
                         _("A “/” separates folders in a path."));
        } else {
            res = g_strdup(t);
            break;
        }
    }
    gtk_widget_destroy(d);
    return res;
}

/* ---- renombrar ------------------------------------------------------ */

char *
rename_file(GtkWindow *parent, GFile *file)
{
    GFileInfo *info;
    GError    *err = NULL;
    char      *old, *name, *res = NULL;
    gboolean   is_dir;

    info = g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_DISPLAY_NAME ","
                             G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                             NULL, &err);
    if (!info) {
        error_dialog(parent, _("Could not rename"), err->message);
        g_error_free(err);
        return NULL;
    }
    old = g_strdup(g_file_info_get_display_name(info));
    is_dir = g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY;
    g_object_unref(info);

    while ((name = ask_name(parent, _("Rename"), _("New name:"), old, !is_dir, _("_Rename")))) {
        GFile *dest;
        if (g_str_equal(name, old)) {
            g_free(name);
            break;
        }
        dest = g_file_set_display_name(file, name, NULL, &err);
        if (dest) {
            res = g_file_get_basename(dest);
            g_object_unref(dest);
            g_free(name);
            break;
        }
        if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
            char *msg = g_strdup_printf(_("There is already something called “%s” here"), name);
            error_dialog(parent, msg, _("Choose another name."));
            g_free(msg);
        } else {
            error_dialog(parent, _("Could not rename"), err->message);
        }
        g_clear_error(&err);
        g_free(old);
        old = name;   /* se vuelve a ofrecer lo que se escribió */
    }
    g_free(old);
    return res;
}

/* ---- carpeta nueva -------------------------------------------------- */

char *
new_folder(GtkWindow *parent, GFile *dir)
{
    char  *base = g_strdup(_("New Folder")), *name, *res = NULL;
    GFile *f = g_file_get_child_for_display_name(dir, base, NULL);
    int    n = 2;

    /* "Carpeta nueva", "Carpeta nueva 2"… el primero libre */
    while (f && g_file_query_exists(f, NULL)) {
        g_object_unref(f);
        g_free(base);
        base = g_strdup_printf("%s %d", _("New Folder"), n++);
        f = g_file_get_child_for_display_name(dir, base, NULL);
    }
    if (f)
        g_object_unref(f);

    while ((name = ask_name(parent, _("New Folder"), _("Folder name:"), base, FALSE, _("C_reate")))) {
        GError *err = NULL;
        f = g_file_get_child_for_display_name(dir, name, &err);
        if (f && g_file_make_directory(f, NULL, &err)) {
            res = g_file_get_basename(f);
            g_object_unref(f);
            g_free(name);
            break;
        }
        if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
            char *msg = g_strdup_printf(_("There is already something called “%s” here"), name);
            error_dialog(parent, msg, _("Choose another name."));
            g_free(msg);
        } else {
            error_dialog(parent, _("Could not create the folder"), err ? err->message : NULL);
        }
        g_clear_error(&err);
        if (f)
            g_object_unref(f);
        g_free(base);
        base = name;
    }
    g_free(base);
    return res;
}

/* ---- papelera ------------------------------------------------------- */

/* Manda los archivos a la papelera (se pueden recuperar desde ahí, así que
 * no pregunta). Devuelve cuántos se mandaron. */
int
trash_files(GtkWindow *parent, GList *files)
{
    GList   *l;
    GString *failed = g_string_new(NULL);
    char    *first_err = NULL;
    int      ok = 0, bad = 0;
    gboolean unsupported = FALSE;

    for (l = files; l; l = l->next) {
        GError *err = NULL;
        if (g_file_trash(l->data, NULL, &err)) {
            ok++;
            continue;
        }
        bad++;
        if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED))
            unsupported = TRUE;
        if (bad <= 5) {
            char *b = g_file_get_basename(l->data);
            char *d = g_filename_display_name(b);
            g_string_append_printf(failed, "%s\n", d);
            g_free(d);
            g_free(b);
        }
        if (!first_err)
            first_err = g_strdup(err->message);
        g_error_free(err);
    }
    if (bad) {
        char *msg = g_strdup_printf(ngettext("%d item could not be moved to the trash",
                                             "%d items could not be moved to the trash", bad), bad);
        char *sec = g_strdup_printf("%s%s\n%s", failed->str, bad > 5 ? "…\n" : "",
                                    unsupported ? _("This disk has no trash (for example, some USB "
                                                    "sticks or network folders).")
                                                : first_err);
        error_dialog(parent, msg, sec);
        g_free(sec);
        g_free(msg);
    }
    g_free(first_err);
    g_string_free(failed, TRUE);
    return ok;
}
