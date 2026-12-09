/* jobs.c - copiar, mover y borrar en segundo plano, con progreso
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Cada tarea corre en su propio hilo. El hilo nunca toca GTK: deja el
 * avance en la estructura (con un mutex) y la ventana de progreso lo lee
 * cada 200 ms. Cuando hace falta preguntar algo (el archivo ya existe, un
 * error), el hilo espera y la pregunta se hace en el hilo principal.
 *
 * Mover dentro del mismo disco es un simple renombre (instantáneo); entre
 * discos se copia y después se borra el original.
 */
#include <string.h>
#include "crowfiler.h"

#include "jobs-priv.h"

/* ---- utilidades del hilo ------------------------------------------- */

static void
set_current(Job *j, GFile *f)
{
    char *b = g_file_get_basename(f);
    char *d = g_filename_display_name(b);
    g_mutex_lock(&j->lock);
    g_free(j->current);
    j->current = d;
    g_mutex_unlock(&j->lock);
    g_free(b);
}

static gboolean ask_idle(gpointer data);

/* Si está en pausa, el hilo espera acá (también en medio de un archivo
 * grande: g_file_copy llama a progress_cb y se queda esperando). */
static void
wait_if_paused(Job *j)
{
    g_mutex_lock(&j->lock);
    while (j->paused && !g_cancellable_is_cancelled(j->cancel))
        g_cond_wait(&j->cond, &j->lock);
    g_mutex_unlock(&j->lock);
}

/* Pregunta y espera la respuesta (se llama desde el hilo). */
static void
size_mtime(GFile *f, goffset *size, guint64 *mtime)
{
    GFileInfo *i = f ? g_file_query_info(f, G_FILE_ATTRIBUTE_STANDARD_SIZE ","
                                         G_FILE_ATTRIBUTE_TIME_MODIFIED,
                                         G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL) : NULL;
    *size = i ? g_file_info_get_size(i) : 0;
    *mtime = i ? g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_TIME_MODIFIED) : 0;
    if (i)
        g_object_unref(i);
}

static int
ask(Job *j, AskKind kind, GFile *src, GFile *dst, const char *msg, gboolean is_dir)
{
    int     a;
    goffset ss, ds;
    guint64 sm, dm;

    size_mtime(src, &ss, &sm);
    size_mtime(dst, &ds, &dm);
    g_mutex_lock(&j->lock);
    j->ask_src_size = ss;
    j->ask_dst_size = ds;
    j->ask_src_mtime = sm;
    j->ask_dst_mtime = dm;
    g_free(j->ask_newname);
    j->ask_newname = NULL;
    j->ask = kind;
    j->ask_src = src ? g_file_get_parse_name(src) : NULL;
    j->ask_dst = dst ? g_file_get_parse_name(dst) : NULL;
    j->ask_msg = g_strdup(msg);
    j->ask_is_dir = is_dir;
    j->answer = -1;
    g_idle_add(ask_idle, j);
    while (j->answer < 0)
        g_cond_wait(&j->cond, &j->lock);
    a = j->answer;
    g_free(j->ask_src);
    g_free(j->ask_dst);
    g_free(j->ask_msg);
    j->ask_src = j->ask_dst = j->ask_msg = NULL;
    j->ask = ASK_NONE;
    g_mutex_unlock(&j->lock);
    if (a == ANS_CANCEL) {
        g_cancellable_cancel(j->cancel);
        g_mutex_lock(&j->lock);
        j->paused = FALSE;
        g_cond_broadcast(&j->cond);
        g_mutex_unlock(&j->lock);
    }
    return a;
}

void
note_error(Job *j, const char *msg)
{
    j->errors++;
    if (!j->first_error)
        j->first_error = g_strdup(msg);
}

/* Error durante la tarea: preguntar (saltar / cancelar) salvo que ya se
 * haya elegido saltar todos. Devuelve TRUE si hay que seguir. */
static gboolean
handle_error(Job *j, GFile *f, GError *err)
{
    int a;

    if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        return FALSE;
    note_error(j, err->message);
    if (j->skip_errors)
        return TRUE;
    a = ask(j, ASK_ERROR, f, NULL, err->message, FALSE);
    return a == ANS_SKIP;
}

/* "foto.jpg" -> "foto (copia).jpg", "foto (copia 2).jpg"… libre en dir */
static GFile *
free_name(GFile *dir, GFile *src)
{
    char       *base = g_file_get_basename(src);
    const char *dot = strrchr(base, '.');
    char       *stem = dot && dot != base ? g_strndup(base, dot - base) : g_strdup(base);
    const char *ext = dot && dot != base ? dot : "";
    GFile      *f = NULL;
    int         n;

    for (n = 1; n < 10000; n++) {
        char *name = n == 1 ? g_strdup_printf("%s (%s)%s", stem, _("copy"), ext)
                            : g_strdup_printf("%s (%s %d)%s", stem, _("copy"), n, ext);
        if (f)
            g_object_unref(f);
        f = g_file_get_child(dir, name);
        g_free(name);
        if (!g_file_query_exists(f, NULL))
            break;
    }
    g_free(stem);
    g_free(base);
    return f;
}

/* ---- recorrer para contar ------------------------------------------- */

static void
scan(Job *j, GFile *f)
{
    GFileInfo *info = g_file_query_info(f, G_FILE_ATTRIBUTE_STANDARD_TYPE ","
                                        G_FILE_ATTRIBUTE_STANDARD_SIZE,
                                        G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, j->cancel, NULL);
    if (!info)
        return;
    g_mutex_lock(&j->lock);
    j->files_total++;
    if (g_file_info_get_file_type(info) != G_FILE_TYPE_DIRECTORY)
        j->bytes_total += g_file_info_get_size(info);
    g_mutex_unlock(&j->lock);
    if (g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY) {
        GFileEnumerator *en = g_file_enumerate_children(f, G_FILE_ATTRIBUTE_STANDARD_NAME,
                                  G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, j->cancel, NULL);
        GFileInfo *ci;
        while (en && (ci = g_file_enumerator_next_file(en, j->cancel, NULL))) {
            GFile *c = g_file_get_child(f, g_file_info_get_name(ci));
            scan(j, c);
            g_object_unref(c);
            g_object_unref(ci);
        }
        if (en)
            g_object_unref(en);
    }
    g_object_unref(info);
}

/* ---- borrar ---------------------------------------------------------- */

static gboolean
delete_rec(Job *j, GFile *f)
{
    GError    *err = NULL;
    GFileInfo *info;

    wait_if_paused(j);
    if (g_cancellable_is_cancelled(j->cancel))
        return FALSE;
    set_current(j, f);
    info = g_file_query_info(f, G_FILE_ATTRIBUTE_STANDARD_TYPE ","
                             G_FILE_ATTRIBUTE_STANDARD_SIZE,
                             G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, j->cancel, NULL);
    if (info && g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY) {
        GFileEnumerator *en = g_file_enumerate_children(f, G_FILE_ATTRIBUTE_STANDARD_NAME,
                                  G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, j->cancel, &err);
        GFileInfo *ci;
        if (!en) {
            gboolean go = handle_error(j, f, err);
            g_error_free(err);
            g_object_unref(info);
            return go;
        }
        while ((ci = g_file_enumerator_next_file(en, j->cancel, NULL))) {
            GFile   *c = g_file_get_child(f, g_file_info_get_name(ci));
            gboolean go = delete_rec(j, c);
            g_object_unref(c);
            g_object_unref(ci);
            if (!go) {
                g_object_unref(en);
                g_object_unref(info);
                return FALSE;
            }
        }
        g_object_unref(en);
    }
    while (!g_file_delete(f, j->cancel, &err)) {
        gboolean go;
        if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
            g_error_free(err);
            if (info)
                g_object_unref(info);
            return FALSE;
        }
        go = handle_error(j, f, err);
        g_clear_error(&err);
        if (info)
            g_object_unref(info);
        return go;
    }
    g_mutex_lock(&j->lock);
    j->files_done++;
    if (info && g_file_info_get_file_type(info) != G_FILE_TYPE_DIRECTORY)
        j->bytes_done += g_file_info_get_size(info);
    g_mutex_unlock(&j->lock);
    if (info)
        g_object_unref(info);
    return TRUE;
}

/* ---- copiar ---------------------------------------------------------- */

static void
progress_cb(goffset current, goffset total, gpointer data)
{
    Job *j = data;
    g_mutex_lock(&j->lock);
    j->cur_done = current;
    g_mutex_unlock(&j->lock);
    wait_if_paused(j);
}

/* Copia el contenido por tandas de 256 KB, con nuestro propio bucle en
 * vez de g_file_copy: así el avance y la pausa funcionan igual con
 * cualquier versión de GLib y en cualquier disco (g_file_copy a veces
 * copia todo de una sin avisar). Los enlaces y archivos especiales sí
 * van por g_file_copy. */
#define CHUNK (256 * 1024)

static gboolean
copy_data(Job *j, GFile *src, GFile *dst, gboolean overwrite, goffset expected, GError **err)
{
    GFileInputStream  *in;
    GFileOutputStream *out;
    guchar            *buf;
    gssize             n;
    goffset            done = 0;
    gboolean           ok = TRUE;

    in = g_file_read(src, j->cancel, err);
    if (!in)
        return FALSE;
    out = overwrite ? g_file_replace(dst, NULL, FALSE, G_FILE_CREATE_REPLACE_DESTINATION, j->cancel, err)
                    : g_file_create(dst, G_FILE_CREATE_NONE, j->cancel, err);
    if (!out) {
        g_object_unref(in);
        return FALSE;
    }
    buf = g_malloc(CHUNK);
    while ((n = g_input_stream_read(G_INPUT_STREAM(in), buf, CHUNK, j->cancel, err)) > 0) {
        if (!g_output_stream_write_all(G_OUTPUT_STREAM(out), buf, n, NULL, j->cancel, err)) {
            ok = FALSE;
            break;
        }
        done += n;
        progress_cb(done, 0, j);   /* también espera si está en pausa */
    }
    if (n < 0)
        ok = FALSE;
    /* integridad: lo escrito tiene que ser el archivo entero */
    if (ok && expected >= 0 && done != expected) {
        char *a = format_size(done), *b = format_size(expected);
        g_set_error(err, G_IO_ERROR, G_IO_ERROR_FAILED,
                    _("Incomplete copy: %s of %s were written"), a, b);
        g_free(a);
        g_free(b);
        ok = FALSE;
    }
    g_free(buf);
    g_input_stream_close(G_INPUT_STREAM(in), NULL, NULL);
    if (!g_output_stream_close(G_OUTPUT_STREAM(out), NULL, ok ? err : NULL))
        ok = FALSE;
    g_object_unref(in);
    g_object_unref(out);
    if (ok)   /* permisos y fechas como el original */
        g_file_copy_attributes(src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA,
                               NULL, NULL);
    else
        g_file_delete(dst, NULL, NULL);   /* no dejar un archivo a medias */
    return ok;
}

/* Qué hacer si dst ya existe: devuelve el destino a usar (ref nueva),
 * o NULL para saltar. *overwrite y *merge dicen cómo seguir. */
static GFile *
resolve_conflict(Job *j, GFile *src, GFile *dst, gboolean is_dir, gboolean *overwrite, gboolean *merge)
{
    /* "aplicar a todos" no vale para renombrar: cada uno lleva su nombre */
    int a;

    *overwrite = *merge = FALSE;
    if (!g_file_query_exists(dst, NULL))
        return g_object_ref(dst);
    if (g_file_equal(src, dst))   /* pegar en la misma carpeta: una copia */
        return free_name(g_file_get_parent(dst), src);
    a = j->conflict_all ? j->conflict_all : ask(j, ASK_CONFLICT, src, dst, NULL, is_dir);
    if (a == ANS_RENAME && !j->ask_newname)
        a = ANS_KEEP_BOTH;
    switch (a) {
    case ANS_REPLACE:
        if (is_dir)
            *merge = TRUE;     /* carpetas: se combinan, no se borra nada */
        else
            *overwrite = TRUE;
        return g_object_ref(dst);
    case ANS_KEEP_BOTH: {
        GFile *parent = g_file_get_parent(dst);
        GFile *f = free_name(parent, src);
        g_object_unref(parent);
        return f;
    }
    case ANS_RENAME: {
        /* el nombre que se escribió (si ese también existe, se vuelve a preguntar) */
        GFile *parent = g_file_get_parent(dst);
        GFile *f = g_file_get_child_for_display_name(parent, j->ask_newname, NULL);
        g_object_unref(parent);
        if (f && g_file_query_exists(f, NULL)) {
            GFile *r = resolve_conflict(j, src, f, is_dir, overwrite, merge);
            g_object_unref(f);
            return r;
        }
        return f;
    }
    default:
        return NULL;   /* saltar o cancelar */
    }
}

static gboolean
copy_rec(Job *j, GFile *src, GFile *dst_in, gboolean top)
{
    GFileInfo *info;
    GError    *err = NULL;
    gboolean   is_dir, overwrite, merge;
    GFile     *dst;

    wait_if_paused(j);
    if (g_cancellable_is_cancelled(j->cancel))
        return FALSE;
    set_current(j, src);
    info = g_file_query_info(src, G_FILE_ATTRIBUTE_STANDARD_TYPE "," G_FILE_ATTRIBUTE_STANDARD_SIZE ","
                             G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK,
                             G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, j->cancel, &err);
    if (!info) {
        gboolean go = handle_error(j, src, err);
        g_error_free(err);
        return go;
    }
    is_dir = g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY;
    dst = resolve_conflict(j, src, dst_in, is_dir, &overwrite, &merge);
    if (!dst) {   /* saltado: se cuenta como hecho para la barra */
        g_mutex_lock(&j->lock);
        j->files_done++;
        if (!is_dir)
            j->bytes_done += g_file_info_get_size(info);
        g_mutex_unlock(&j->lock);
        g_object_unref(info);
        return !g_cancellable_is_cancelled(j->cancel);
    }
    if (top) {
        g_mutex_lock(&j->lock);
        j->created = g_list_append(j->created, g_file_get_basename(dst));
        g_mutex_unlock(&j->lock);
    }

    if (is_dir) {
        GFileEnumerator *en;
        GFileInfo       *ci;

        if (!merge && !g_file_make_directory(dst, j->cancel, &err)) {
            gboolean go = handle_error(j, dst, err);
            g_error_free(err);
            g_object_unref(dst);
            g_object_unref(info);
            return go;
        }
        en = g_file_enumerate_children(src, G_FILE_ATTRIBUTE_STANDARD_NAME,
                                       G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, j->cancel, &err);
        if (!en) {
            gboolean go = handle_error(j, src, err);
            g_error_free(err);
            g_object_unref(dst);
            g_object_unref(info);
            return go;
        }
        while ((ci = g_file_enumerator_next_file(en, j->cancel, NULL))) {
            GFile   *cs = g_file_get_child(src, g_file_info_get_name(ci));
            GFile   *cd = g_file_get_child(dst, g_file_info_get_name(ci));
            gboolean go = copy_rec(j, cs, cd, FALSE);
            g_object_unref(cs);
            g_object_unref(cd);
            g_object_unref(ci);
            if (!go) {
                g_object_unref(en);
                g_object_unref(dst);
                g_object_unref(info);
                return FALSE;
            }
        }
        g_object_unref(en);
        /* permisos y fechas de la carpeta, al final */
        g_file_copy_attributes(src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA,
                               NULL, NULL);
        /* al mover: la carpeta de origen se quita solo si quedó vacía */
        if (j->kind == JOB_MOVE)
            g_file_delete(src, NULL, NULL);
    } else {
        GFileCopyFlags fl = G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA;
        if (overwrite)
            fl |= G_FILE_COPY_OVERWRITE;
        g_mutex_lock(&j->lock);
        j->cur_done = 0;
        g_mutex_unlock(&j->lock);
        gboolean plain = g_file_info_get_file_type(info) == G_FILE_TYPE_REGULAR &&
                         !g_file_info_get_is_symlink(info);
        while (!(plain ? copy_data(j, src, dst, overwrite, g_file_info_get_size(info), &err)
                       : g_file_copy(src, dst, fl, j->cancel, progress_cb, j, &err))) {
            gboolean go;
            if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
                g_file_delete(dst, NULL, NULL);   /* no dejar un archivo a medias */
                g_error_free(err);
                g_object_unref(dst);
                g_object_unref(info);
                return FALSE;
            }
            go = handle_error(j, src, err);
            g_clear_error(&err);
            g_object_unref(dst);
            g_object_unref(info);
            return go;
        }
        g_mutex_lock(&j->lock);
        j->bytes_done += g_file_info_get_size(info);
        j->cur_done = 0;
        g_mutex_unlock(&j->lock);
        /* mover entre discos: el original se borra recién con la copia
         * entera y verificada; lo saltado o fallido queda donde estaba */
        if (j->kind == JOB_MOVE) {
            GError *derr = NULL;
            if (!g_file_delete(src, NULL, &derr)) {
                note_error(j, derr->message);
                g_error_free(derr);
            }
        }
    }
    g_mutex_lock(&j->lock);
    j->files_done++;
    g_mutex_unlock(&j->lock);
    g_object_unref(dst);
    g_object_unref(info);
    return TRUE;
}

/* ---- el hilo --------------------------------------------------------- */

static gboolean job_finished_idle(gpointer data);

static gpointer
job_thread(gpointer data)
{
    Job   *j = data;
    GList *l, *todo = NULL;

    if (j->kind == JOB_MOVE) {
        /* primero, renombrar lo que está en el mismo disco (instantáneo) */
        for (l = j->sources; l && !g_cancellable_is_cancelled(j->cancel); l = l->next) {
            GFile  *src = l->data;
            char   *b = g_file_get_basename(src);
            GFile  *dst = g_file_get_child(j->dest, b);
            GError *err = NULL;

            g_free(b);
            set_current(j, src);
            if (g_file_equal(src, dst)) {   /* soltar en la misma carpeta */
                g_object_unref(dst);
                continue;
            }
            if (!g_file_query_exists(dst, NULL) &&
                g_file_move(src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_NO_FALLBACK_FOR_MOVE |
                            G_FILE_COPY_ALL_METADATA, j->cancel, NULL, NULL, &err)) {
                g_mutex_lock(&j->lock);
                j->created = g_list_append(j->created, g_file_get_basename(dst));
                g_mutex_unlock(&j->lock);
            } else {
                todo = g_list_append(todo, g_object_ref(src));   /* copiar y borrar */
            }
            g_clear_error(&err);
            g_object_unref(dst);
        }
    } else {
        for (l = j->sources; l; l = l->next)
            todo = g_list_append(todo, g_object_ref(l->data));
    }

    g_mutex_lock(&j->lock);
    j->scanning = TRUE;
    g_mutex_unlock(&j->lock);
    for (l = todo; l && !g_cancellable_is_cancelled(j->cancel); l = l->next)
        scan(j, l->data);
    g_mutex_lock(&j->lock);
    j->scanning = FALSE;
    j->start_us = g_get_monotonic_time();
    g_mutex_unlock(&j->lock);

    if (j->kind == JOB_COMPRESS || j->kind == JOB_EXTRACT) {
        archive_run(j);           /* archive.c */
        g_list_free_full(todo, g_object_unref);
        todo = NULL;
    }
    for (l = todo; l && !g_cancellable_is_cancelled(j->cancel); l = l->next) {
        GFile *src = l->data;
        if (j->kind == JOB_DELETE) {
            if (!delete_rec(j, src))
                break;
        } else {
            char    *b = g_file_get_basename(src);
            GFile   *dst = g_file_get_child(j->dest, b);
            gboolean ok;
            int      errs = j->errors;
            g_free(b);
            ok = copy_rec(j, src, dst, TRUE);
            g_object_unref(dst);
            (void)errs;
            if (!ok)
                break;
        }
    }
    g_list_free_full(todo, g_object_unref);

    g_mutex_lock(&j->lock);
    j->finished = TRUE;
    g_mutex_unlock(&j->lock);
    g_idle_add(job_finished_idle, j);
    return NULL;
}

/* ---- hilo principal: ventana de progreso ----------------------------- */

static const char *
verb(Job *j)
{
    switch (j->kind) {
    case JOB_COPY:   return _("Copying");
    case JOB_MOVE:   return _("Moving");
    case JOB_COMPRESS: return _("Compressing");
    case JOB_EXTRACT:  return _("Extracting");
    default:         return _("Deleting");
    }
}

static void
on_cancel(GtkWidget *w, Job *j)
{
    g_cancellable_cancel(j->cancel);
    g_mutex_lock(&j->lock);
    j->paused = FALSE;            /* que el hilo se despierte y termine */
    g_cond_broadcast(&j->cond);
    g_mutex_unlock(&j->lock);
    gtk_widget_set_sensitive(w, FALSE);
    gtk_widget_set_sensitive(j->pause, FALSE);
}

static gboolean update_progress(gpointer data);

static void
on_pause(GtkWidget *w, Job *j)
{
    g_mutex_lock(&j->lock);
    j->paused = !j->paused;
    if (j->paused)
        j->pause_since = g_get_monotonic_time();
    else {
        j->paused_us += g_get_monotonic_time() - j->pause_since;
        g_cond_broadcast(&j->cond);
    }
    gtk_button_set_label(GTK_BUTTON(w), j->paused ? _("_Resume") : _("_Pause"));
    gtk_button_set_image(GTK_BUTTON(w), gtk_image_new_from_stock(
        j->paused ? GTK_STOCK_MEDIA_PLAY : GTK_STOCK_MEDIA_PAUSE, GTK_ICON_SIZE_BUTTON));
    g_mutex_unlock(&j->lock);
    update_progress(j);
}

/* Cerrar la ventana a mitad de camino: se pregunta. La copia nunca se
 * corta sin querer. */
static gboolean
on_win_delete(GtkWidget *w, GdkEvent *ev, Job *j)
{
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(w), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                          GTK_BUTTONS_NONE, "%s",
                                          _("The operation is still running. Cancel it?"));
    int r;
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s",
        _("What was already copied stays where it is. To keep the window out of the "
          "way, minimize it instead."));
    gtk_dialog_add_buttons(GTK_DIALOG(d), _("_Keep Going"), GTK_RESPONSE_REJECT,
                           _("_Cancel the Operation"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_REJECT);
    gtk_window_set_title(GTK_WINDOW(d), CROW_NAME);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    if (r == GTK_RESPONSE_ACCEPT && !g_cancellable_is_cancelled(j->cancel)) {
        g_cancellable_cancel(j->cancel);
        g_mutex_lock(&j->lock);
        j->paused = FALSE;
        g_cond_broadcast(&j->cond);
        g_mutex_unlock(&j->lock);
    }
    return TRUE;   /* se cierra sola al terminar */
}

static GtkWidget *
row(GtkWidget *table, int r, const char *title)
{
    GtkWidget *t = gtk_label_new(NULL), *v = gtk_label_new("");
    char      *m = g_markup_printf_escaped("<b>%s</b>", title);
    gtk_label_set_markup(GTK_LABEL(t), m);
    g_free(m);
    gtk_misc_set_alignment(GTK_MISC(t), 1, 0.5);
    gtk_misc_set_alignment(GTK_MISC(v), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(v), PANGO_ELLIPSIZE_MIDDLE);
    gtk_table_attach(GTK_TABLE(table), t, 0, 1, r, r + 1, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(table), v, 1, 2, r, r + 1, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
    return v;
}

/* Como la de PCManFM: desde, hacia, archivo actual, barra con
 * porcentaje, lo transferido, velocidad, tiempo que falta, Pausar. */
static void
build_window(Job *j)
{
    GtkWidget *vbox, *table, *bb, *cancel, *icon, *hb;
    GFile     *src_dir = j->sources ? g_file_get_parent(j->sources->data) : NULL;
    char      *s;

    j->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(j->win), verb(j));
    /* una ventana común, con su decoración: se mueve, se minimiza y
     * aparece en la barra de tareas con el porcentaje en el título */
    gtk_window_set_icon_name(GTK_WINDOW(j->win), "crowfiler");
    gtk_window_set_role(GTK_WINDOW(j->win), "crowfiler-progress");
    gtk_widget_set_size_request(j->win, 460, -1);
    gtk_window_set_resizable(GTK_WINDOW(j->win), FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(j->win), 12);
    g_signal_connect(j->win, "delete-event", G_CALLBACK(on_win_delete), j);

    vbox = gtk_vbox_new(FALSE, 8);
    hb = gtk_hbox_new(FALSE, 12);
    if (j->kind == JOB_COMPRESS || j->kind == JOB_EXTRACT)
        icon = gtk_image_new_from_icon_name("package-x-generic", GTK_ICON_SIZE_DIALOG);
    else
        icon = gtk_image_new_from_stock(j->kind == JOB_DELETE ? GTK_STOCK_DELETE :
                                        j->kind == JOB_MOVE ? GTK_STOCK_GO_FORWARD : GTK_STOCK_COPY,
                                        GTK_ICON_SIZE_DIALOG);
    j->title = gtk_label_new(NULL);
    s = g_markup_printf_escaped("<big><b>%s</b></big>",
                                j->kind == JOB_COPY ? _("Copying files") :
                                j->kind == JOB_MOVE ? _("Moving files") :
                                j->kind == JOB_COMPRESS ? _("Compressing files") :
                                j->kind == JOB_EXTRACT ? _("Extracting files") : _("Deleting files"));
    gtk_label_set_markup(GTK_LABEL(j->title), s);
    g_free(s);
    gtk_misc_set_alignment(GTK_MISC(j->title), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(hb), icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), j->title, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hb, FALSE, FALSE, 0);

    table = gtk_table_new(3, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(table), 4);
    gtk_table_set_col_spacings(GTK_TABLE(table), 8);
    j->from = row(table, 0, _("From:"));
    j->to = j->dest ? row(table, 1, _("To:")) : NULL;
    j->label = row(table, 2, j->kind == JOB_COMPRESS || j->kind == JOB_EXTRACT
                                ? _("Archive:") : _("File:"));
    if (src_dir) {
        s = display_path(src_dir);
        gtk_label_set_text(GTK_LABEL(j->from), s);
        g_free(s);
        g_object_unref(src_dir);
    }
    if (j->to) {
        s = display_path(j->dest);
        gtk_label_set_text(GTK_LABEL(j->to), s);
        g_free(s);
    }
    gtk_box_pack_start(GTK_BOX(vbox), table, FALSE, FALSE, 0);

    j->bar = gtk_progress_bar_new();
    gtk_box_pack_start(GTK_BOX(vbox), j->bar, FALSE, FALSE, 0);
    j->detail = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(j->detail), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vbox), j->detail, FALSE, FALSE, 0);

    bb = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bb), 6);
    j->pause = gtk_button_new_with_mnemonic(_("_Pause"));
    gtk_button_set_image(GTK_BUTTON(j->pause),
                         gtk_image_new_from_stock(GTK_STOCK_MEDIA_PAUSE, GTK_ICON_SIZE_BUTTON));
    g_signal_connect(j->pause, "clicked", G_CALLBACK(on_pause), j);
    cancel = gtk_button_new_from_stock(GTK_STOCK_CANCEL);
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_cancel), j);
    gtk_container_add(GTK_CONTAINER(bb), j->pause);
    gtk_container_add(GTK_CONTAINER(bb), cancel);
    gtk_box_pack_start(GTK_BOX(vbox), bb, FALSE, FALSE, 4);
    gtk_container_add(GTK_CONTAINER(j->win), vbox);
}

static char *
hms(int secs)
{
    return g_strdup_printf("%02d:%02d:%02d", secs / 3600, secs / 60 % 60, secs % 60);
}

static gboolean
update_progress(gpointer data)
{
    Job     *j = data;
    goffset  done, total;
    guint    fd, ft;
    char    *cur, *s, *a, *b, *pct;
    gboolean scanning, paused, verifying;
    gboolean arc = j->kind == JOB_COMPRESS || j->kind == JOB_EXTRACT;
    gint64   elapsed;

    g_mutex_lock(&j->lock);
    done = j->bytes_done + j->cur_done;
    total = j->bytes_total;
    fd = j->files_done;
    ft = j->files_total;
    cur = g_strdup(j->current ? j->current : "");
    scanning = j->scanning;
    paused = j->paused;
    verifying = j->verifying;
    elapsed = j->start_us ? g_get_monotonic_time() - j->start_us - j->paused_us
                            - (paused ? g_get_monotonic_time() - j->pause_since : 0) : 0;
    g_mutex_unlock(&j->lock);

    if (!j->shown) {   /* las tareas cortas no muestran ventana */
        build_window(j);
        gtk_widget_show_all(j->win);
        j->shown = TRUE;
    }
    gtk_label_set_text(GTK_LABEL(j->label), cur);
    if (scanning) {
        gtk_progress_bar_pulse(GTK_PROGRESS_BAR(j->bar));
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(j->bar), NULL);
        s = g_strdup_printf(_("Preparing… %u items"), ft);
    } else if (verifying) {
        gtk_progress_bar_pulse(GTK_PROGRESS_BAR(j->bar));
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(j->bar), NULL);
        gtk_window_set_title(GTK_WINDOW(j->win), _("Checking the archive"));
        s = g_strdup(_("Checking that the archive is complete and can be read…"));
    } else if (arc) {   /* sin cantidad de elementos: no se sabe de antemano */
        double frac = total > 0 ? CLAMP((double)done / total, 0, 1) : 0;
        pct = g_strdup_printf("%d %%", (int)(frac * 100));
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(j->bar), frac);
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(j->bar), pct);
        g_free(pct);
        pct = g_strdup_printf("%d %% — %s — %s", (int)(frac * 100),
                              paused ? _("Paused") : verb(j), CROW_NAME);
        gtk_window_set_title(GTK_WINDOW(j->win), pct);
        g_free(pct);
        a = format_size(MIN(done, total));
        b = format_size(total);
        if (paused) {
            s = g_strdup_printf(_("Paused — %s of %s"), a, b);
        } else if (elapsed > 2 * G_USEC_PER_SEC && done > 0 && total > done) {
            double rate = done / (elapsed / (double)G_USEC_PER_SEC);
            char  *left = hms((int)((total - done) / rate) + 1);
            char  *sp = format_size((goffset)rate);
            s = g_strdup_printf(_("%s of %s (%s/s) — %s left"), a, b, sp, left);
            g_free(sp);
            g_free(left);
        } else {
            s = g_strdup_printf(_("%s of %s"), a, b);
        }
        g_free(a);
        g_free(b);
    } else {
        double frac = total > 0 ? (double)done / total : ft ? (double)fd / ft : 0;
        frac = CLAMP(frac, 0, 1);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(j->bar), frac);
        pct = g_strdup_printf("%d %%", (int)(frac * 100));
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(j->bar), pct);
        g_free(pct);
        pct = g_strdup_printf("%d %% — %s — %s", (int)(frac * 100),
                              paused ? _("Paused") : verb(j), CROW_NAME);
        gtk_window_set_title(GTK_WINDOW(j->win), pct);
        g_free(pct);
        a = format_size(done);
        b = format_size(total);
        if (paused) {
            s = g_strdup_printf(_("Paused — %s of %s, %u of %u items"), a, b, fd, ft);
        } else if (elapsed > 2 * G_USEC_PER_SEC && done > 0 && total > done) {
            double rate = done / (elapsed / (double)G_USEC_PER_SEC);
            char  *left = hms((int)((total - done) / rate) + 1);
            char  *sp = format_size((goffset)rate);
            s = g_strdup_printf(_("%s of %s (%s/s) — %u of %u items — %s left"),
                                a, b, sp, fd, ft, left);
            g_free(sp);
            g_free(left);
        } else {
            s = g_strdup_printf(_("%s of %s — %u of %u items"), a, b, fd, ft);
        }
        g_free(a);
        g_free(b);
    }
    gtk_label_set_text(GTK_LABEL(j->detail), s);
    g_free(s);
    g_free(cur);
    return TRUE;
}

/* Primer aviso a los 600 ms: si todavía no terminó, aparece la ventana. */
static gboolean
first_update(gpointer data)
{
    Job *j = data;
    update_progress(j);
    j->timer = g_timeout_add(200, update_progress, j);
    return FALSE;
}

/* ---- preguntas -------------------------------------------------------- */

static GtkWidget *
file_box(const char *title, const char *path, goffset size, guint64 mtime, gboolean is_dir)
{
    GtkWidget *hb = gtk_hbox_new(FALSE, 10), *img, *lbl;
    GFile     *f = g_file_parse_name(path);
    char      *uri = g_file_get_uri(f);
    char      *sz = is_dir ? g_strdup(_("folder")) : format_size(size);
    char      *tm = format_time((gint64)mtime);
    char      *base = g_path_get_basename(path);
    char      *m;
    GdkPixbuf *pix = NULL;

    /* la miniatura, si está en el caché de freedesktop */
    if (!is_dir) {
        GdkPixbuf *t = thumbs_lookup(uri, (gint64)mtime, FALSE);
        if (!t) {
            char *md5 = g_compute_checksum_for_string(G_CHECKSUM_MD5, uri, -1);
            char *png = g_strconcat(md5, ".png", NULL);
            char *file = g_build_filename(g_get_user_cache_dir(), "thumbnails", "normal", png, NULL);
            t = gdk_pixbuf_new_from_file(file, NULL);
            g_free(file);
            g_free(png);
            g_free(md5);
        }
        if (t) {
            pix = thumbs_decorate(t, 64);
            g_object_unref(t);
        }
    }
    if (!pix) {
        char  *ct = g_content_type_guess(base, NULL, 0, NULL);
        GIcon *gi = is_dir ? g_themed_icon_new("folder") : g_content_type_get_icon(ct);
        pix = icon_for_gicon(gi, 48, is_dir);
        g_object_unref(gi);
        g_free(ct);
    }
    img = gtk_image_new_from_pixbuf(pix);
    g_object_unref(pix);
    gtk_widget_set_size_request(img, 68, -1);
    m = g_markup_printf_escaped("<b>%s</b>\n%s\n<small>%s · %s</small>", title, base, sz, tm);
    lbl = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(lbl), m);
    gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_MIDDLE);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(hb), img, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), lbl, TRUE, TRUE, 0);
    g_free(m);
    g_free(base);
    g_free(tm);
    g_free(sz);
    g_free(uri);
    g_object_unref(f);
    return hb;
}

static void
on_rename_clicked(GtkButton *b, GtkDialog *d)
{
    gtk_dialog_response(d, ANS_RENAME);
}

static void
on_rename_changed(GtkEditable *e, GtkWidget *btn)
{
    gtk_widget_set_sensitive(btn, *gtk_entry_get_text(GTK_ENTRY(e)) != '\0');
}

/* Pregunta como PCManFM cuando el nombre ya existe en el destino:
 * los dos archivos a la vista, y mantener, sobrescribir o renombrar. */
static int
ask_conflict(Job *j, GtkWindow *parent, char **newname)
{
    GtkWidget *d, *area, *head, *chk, *hb, *entry, *rename_btn, *sep;
    gboolean   dir = j->ask_is_dir;
    char      *name = g_path_get_basename(j->ask_dst);
    char      *disp = g_filename_display_name(name);
    char      *m, *suggest;
    GFile     *ds = g_file_parse_name(j->ask_dst), *parent_dir = g_file_get_parent(ds);
    GFile     *src = g_file_parse_name(j->ask_src), *fn = free_name(parent_dir, src);
    int        r;

    suggest = g_file_get_basename(fn);
    d = gtk_dialog_new_with_buttons(dir ? _("Confirm folder merge") : _("Confirm file replace"),
                                    parent, GTK_DIALOG_MODAL, NULL, NULL);
    gtk_dialog_add_button(GTK_DIALOG(d), GTK_STOCK_CANCEL, ANS_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(d), _("_Skip (keep the existing one)"), ANS_SKIP);
    gtk_dialog_add_button(GTK_DIALOG(d), dir ? _("_Merge") : _("_Overwrite"), ANS_REPLACE);
    gtk_dialog_set_default_response(GTK_DIALOG(d), ANS_SKIP);
    gtk_window_set_resizable(GTK_WINDOW(d), FALSE);
    area = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(d), 8);
    gtk_box_set_spacing(GTK_BOX(area), 10);

    head = gtk_label_new(NULL);
    m = dir ? g_markup_printf_escaped(_("<big><b>There is already a folder called “%s” here.</b></big>\n"
                                        "Merging puts the new files inside it; files with the same "
                                        "name will be asked about one by one."), disp)
            : g_markup_printf_escaped(_("<big><b>There is already a file called “%s” here.</b></big>\n"
                                        "Do you want to replace the existing file with the new one?"), disp);
    gtk_label_set_markup(GTK_LABEL(head), m);
    gtk_label_set_line_wrap(GTK_LABEL(head), TRUE);
    gtk_widget_set_size_request(head, 440, -1);
    gtk_misc_set_alignment(GTK_MISC(head), 0, 0.5);
    g_free(m);
    gtk_box_pack_start(GTK_BOX(area), head, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area),
        file_box(_("Existing file:"), j->ask_dst, j->ask_dst_size, j->ask_dst_mtime, dir), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area),
        file_box(_("New file:"), j->ask_src, j->ask_src_size, j->ask_src_mtime, dir), FALSE, FALSE, 0);
    if (!dir && j->ask_src_mtime && j->ask_dst_mtime && j->ask_src_mtime != j->ask_dst_mtime) {
        GtkWidget *note = gtk_label_new(j->ask_src_mtime > j->ask_dst_mtime
                                        ? _("The new file is more recent.")
                                        : _("The existing file is more recent."));
        gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(area), note, FALSE, FALSE, 0);
    }

    sep = gtk_hseparator_new();
    gtk_box_pack_start(GTK_BOX(area), sep, FALSE, FALSE, 0);
    /* renombrar: con un nombre libre ya propuesto */
    hb = gtk_hbox_new(FALSE, 6);
    entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entry), suggest);
    rename_btn = gtk_button_new_with_mnemonic(_("_Rename the new one"));
    g_signal_connect(entry, "changed", G_CALLBACK(on_rename_changed), rename_btn);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("New name:")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hb), rename_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area), hb, FALSE, FALSE, 0);

    chk = gtk_check_button_new_with_mnemonic(_("_Apply this choice to all the files"));
    gtk_box_pack_start(GTK_BOX(area), chk, FALSE, FALSE, 0);
    gtk_widget_show_all(d);

    g_signal_connect(rename_btn, "clicked", G_CALLBACK(on_rename_clicked), d);
    r = gtk_dialog_run(GTK_DIALOG(d));
    if (r == ANS_RENAME) {
        const char *t = gtk_entry_get_text(GTK_ENTRY(entry));
        if (!*t || strchr(t, '/'))
            r = ANS_KEEP_BOTH;
        else
            *newname = g_strdup(t);
    }
    if (r < 0)
        r = ANS_CANCEL;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk)) && (r == ANS_SKIP || r == ANS_REPLACE))
        j->conflict_all = r;
    else if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk)) && r == ANS_RENAME)
        j->conflict_all = ANS_KEEP_BOTH;   /* para los demás, nombre libre automático */
    gtk_widget_destroy(d);
    g_free(suggest);
    g_object_unref(fn);
    g_object_unref(src);
    g_object_unref(parent_dir);
    g_object_unref(ds);
    g_free(disp);
    g_free(name);
    return r;
}

static gboolean
ask_idle(gpointer data)
{
    Job       *j = data;
    GtkWindow *parent = j->win ? GTK_WINDOW(j->win)
                      : gtk_widget_get_visible(GTK_WIDGET(j->parent)) ? j->parent : NULL;
    int        ans;
    char      *newname = NULL;

    if (j->win) {   /* si estaba minimizada, que se vea la pregunta */
        gtk_window_set_urgency_hint(GTK_WINDOW(j->win), TRUE);
        gtk_window_present(GTK_WINDOW(j->win));
    }
    if (j->ask == ASK_CONFLICT) {
        ans = ask_conflict(j, parent, &newname);
    } else {
        GtkWidget *d, *chk;
        char      *name = g_path_get_basename(j->ask_src ? j->ask_src : "");
        int        r;
        d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_NONE,
                                   _("Problem with “%s”"), name);
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", j->ask_msg);
        gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, ANS_CANCEL,
                               _("_Skip"), ANS_SKIP, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(d), ANS_SKIP);
        gtk_window_set_title(GTK_WINDOW(d), CROW_NAME);
        chk = gtk_check_button_new_with_mnemonic(_("Skip _all errors"));
        gtk_box_pack_start(GTK_BOX(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(d))),
                           chk, FALSE, FALSE, 0);
        gtk_widget_show(chk);
        r = gtk_dialog_run(GTK_DIALOG(d));
        ans = r < 0 ? ANS_CANCEL : r;
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk)) && ans == ANS_SKIP)
            j->skip_errors = TRUE;
        gtk_widget_destroy(d);
        g_free(name);
    }

    if (j->win)
        gtk_window_set_urgency_hint(GTK_WINDOW(j->win), FALSE);
    g_mutex_lock(&j->lock);
    g_free(j->ask_newname);
    j->ask_newname = newname;
    j->answer = ans;
    g_cond_broadcast(&j->cond);
    g_mutex_unlock(&j->lock);
    return FALSE;
}

/* ---- fin --------------------------------------------------------------- */

static GList *jobs;    /* en curso, para no cerrar el programa a mitad */

static gboolean
job_finished_idle(gpointer data)
{
    Job *j = data;

    if (j->timer)
        g_source_remove(j->timer);
    if (j->win)
        gtk_widget_destroy(j->win);
    if (j->errors && !g_cancellable_is_cancelled(j->cancel)) {
        char *msg = j->kind == JOB_COMPRESS ? g_strdup_printf(_("“%s” could not be created"), j->arc_name)
                  : j->kind == JOB_EXTRACT ? g_strdup_printf(_("“%s” could not be extracted"), j->current)
                  : g_strdup_printf(ngettext("%d item could not be processed",
                                             "%d items could not be processed", j->errors), j->errors);
        error_dialog(gtk_widget_get_visible(GTK_WIDGET(j->parent)) ? j->parent : NULL,
                     msg, j->first_error);
        g_free(msg);
    }
    /* la ventana pudo haberse cerrado, o la pestaña cambiado de carpeta:
     * crow_window_job_done mira qué hay ahora, no lo que había al empezar */
    if (j->dest && j->created && !g_cancellable_is_cancelled(j->cancel))
        crow_window_job_done(j->parent, j->dest, j->created, j->shown);
    crow_windows_files_changed();   /* las búsquedas no tienen monitor */
    jobs = g_list_remove(jobs, j);
    g_object_unref(j->parent);
    if (!jobs && crow_window_count() == 0)
        gtk_main_quit();   /* se había cerrado la última ventana mientras copiaba */
    g_list_free_full(j->sources, g_object_unref);
    if (j->dest)
        g_object_unref(j->dest);
    g_list_free_full(j->created, g_free);
    g_object_unref(j->cancel);
    g_free(j->current);
    g_free(j->arc_name);
    g_free(j->ask_newname);
    g_free(j->first_error);
    g_mutex_clear(&j->lock);
    g_cond_clear(&j->cond);
    g_free(j);
    return FALSE;
}

static gboolean
under(GFile *f, GFile *root)
{
    return f && (g_file_equal(f, root) || g_file_has_prefix(f, root));
}

/* ¿Hay alguna tarea que copie o mueva desde o hacia ese dispositivo? */
gboolean
jobs_busy_on(GFile *root)
{
    GList *l, *s;
    for (l = jobs; l; l = l->next) {
        Job *j = l->data;
        if (under(j->dest, root))
            return TRUE;
        for (s = j->sources; s; s = s->next)
            if (under(s->data, root))
                return TRUE;
    }
    return FALSE;
}

gboolean
jobs_running(void)
{
    return jobs != NULL;
}

/* ---- comienzo -------------------------------------------------------- */

static gboolean
inside(GFile *f, GFile *dir)
{
    return g_file_equal(f, dir) || g_file_has_prefix(dir, f);
}

void
job_start(GtkWindow *parent, JobKind kind, GList *sources, GFile *dest)
{
    job_start_archive(parent, kind, sources, dest, 0, NULL);
}

/* Comprimir: sources en dest, con el formato fmt y el nombre name.
 * Extraer: sources tiene un solo comprimido y dest es la carpeta. */
void
job_start_archive(GtkWindow *parent, JobKind kind, GList *sources, GFile *dest,
                  int fmt, const char *name)
{
    Job   *j;
    GList *l;

    if (!sources)
        return;
    /* una carpeta no se puede copiar ni mover adentro de sí misma */
    if (dest && (kind == JOB_COPY || kind == JOB_MOVE))
        for (l = sources; l; l = l->next)
            if (inside(l->data, dest) && !(kind == JOB_COPY && g_file_equal(l->data, dest))) {
                GFile *p = g_file_get_parent(l->data);
                gboolean same = p && g_file_equal(p, dest);
                if (p)
                    g_object_unref(p);
                if (!same) {
                    error_dialog(parent, _("A folder can't go inside itself"),
                                 _("Choose a destination outside the folder."));
                    return;
                }
            }

    j = g_new0(Job, 1);
    j->kind = kind;
    j->parent = g_object_ref(parent);   /* la ventana puede cerrarse antes */
    j->cancel = g_cancellable_new();
    for (l = sources; l; l = l->next)
        j->sources = g_list_append(j->sources, g_object_ref(l->data));
    j->dest = dest ? g_object_ref(dest) : NULL;
    j->arc_fmt = fmt;
    j->arc_name = g_strdup(name);
    g_mutex_init(&j->lock);
    g_cond_init(&j->cond);
    jobs = g_list_prepend(jobs, j);
    j->timer = g_timeout_add(600, first_update, j);
    g_thread_unref(g_thread_new("crowfiler-job", job_thread, j));
}

/* Borrar del todo, después de preguntar. */
void
delete_files(GtkWindow *parent, GList *files, gboolean ask)
{
    GtkWidget *d;
    int        n = g_list_length(files), r;
    char      *what;

    if (!files)
        return;
    if (!ask) {   /* Mayús+Supr: directo */
        job_start(parent, JOB_DELETE, files, NULL);
        return;
    }
    if (n == 1) {
        char *b = g_file_get_basename(files->data);
        what = g_filename_display_name(b);
        g_free(b);
        d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                   _("Delete “%s” permanently?"), what);
    } else {
        d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                   ngettext("Delete %d item permanently?",
                                            "Delete %d items permanently?", n), n);
        what = NULL;
    }
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s",
        _("They won't go to the trash and can't be recovered."));
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           GTK_STOCK_DELETE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    gtk_window_set_title(GTK_WINDOW(d), CROW_NAME);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    g_free(what);
    if (r == GTK_RESPONSE_ACCEPT)
        job_start(parent, JOB_DELETE, files, NULL);
}
