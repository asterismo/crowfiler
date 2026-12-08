/* thumbs.c - miniaturas en un hilo aparte, con el caché freedesktop
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * - Un solo hilo trabajador (la PC tiene 4 GB de RAM): saca de la cola
 *   primero lo último que se pidió, que es lo que se está mirando.
 * - Caché en disco según la especificación de freedesktop.org:
 *   ~/.cache/thumbnails/normal (128 px) y large (256 px), con el MD5 de la
 *   URI como nombre y las claves Thumb::URI y Thumb::MTime. Es el mismo
 *   que usan Thunar, PCManFM, GIMP o LynxView, así que se comparte.
 * - Las imágenes se leen con GdkPixbuf, ya achicadas al cargarlas; para
 *   lo demás (videos, PDF…) se usan los generadores externos de
 *   /usr/share/thumbnailers (los archivos .thumbnailer).
 * - Caché en memoria con límite de tamaño; los pedidos que fallan se
 *   anotan en ~/.cache/thumbnails/fail/crowfiler-VERSIÓN para no repetirlos.
 *
 * El hilo no toca GTK: el resultado vuelve al hilo principal con
 * g_idle_add y ahí lo recibe la pestaña.
 */
#include <string.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include "crowfiler.h"

#define MEM_LIMIT (48 * 1024 * 1024)   /* bytes de miniaturas en memoria */
#define FAIL_DIR  "crowfiler-" CROW_VERSION

static GMutex      lock;
static GCond       cond;
static GQueue      queue = G_QUEUE_INIT;   /* ThumbJob*, el último es el más nuevo */
static GThread    *worker;
static GHashTable *pixbuf_mimes;   /* tipos que lee gdk-pixbuf (solo lectura tras init) */
static GHashTable *thumbnailers;   /* tipo MIME -> línea Exec */
static char       *cache_dir;
static char       *timeout_bin;    /* coreutils timeout, para generadores colgados */

/* ---- caché en memoria (solo en el hilo principal) ------------------- */

static GHashTable *mem;        /* clave -> GdkPixbuf */
static GQueue      mem_order = G_QUEUE_INIT;   /* claves, de la más vieja a la más nueva */
static gsize       mem_bytes;

static gsize
pix_bytes(GdkPixbuf *p)
{
    return (gsize)gdk_pixbuf_get_rowstride(p) * gdk_pixbuf_get_height(p);
}

static char *
mem_key(const char *uri, gint64 mtime, gboolean large)
{
    return g_strdup_printf("%s\n%" G_GINT64_FORMAT "\n%d", uri, mtime, large);
}

GdkPixbuf *
thumbs_lookup(const char *uri, gint64 mtime, gboolean large)
{
    char      *k = mem_key(uri, mtime, large);
    GdkPixbuf *p = mem ? g_hash_table_lookup(mem, k) : NULL;
    GList     *l;

    if (p) {   /* pasa al final: es la más recién usada */
        l = g_queue_find_custom(&mem_order, k, (GCompareFunc)strcmp);
        if (l) {
            g_queue_unlink(&mem_order, l);
            g_queue_push_tail_link(&mem_order, l);
        }
        g_object_ref(p);
    }
    g_free(k);
    return p;
}

static void
mem_store(const char *uri, gint64 mtime, gboolean large, GdkPixbuf *p)
{
    char *k = mem_key(uri, mtime, large);

    if (!mem)
        mem = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, g_object_unref);
    if (g_hash_table_contains(mem, k)) {
        g_free(k);
        return;
    }
    g_hash_table_insert(mem, k, g_object_ref(p));
    g_queue_push_tail(&mem_order, k);
    mem_bytes += pix_bytes(p);
    while (mem_bytes > MEM_LIMIT && mem_order.length > 1) {
        char      *old = g_queue_pop_head(&mem_order);
        GdkPixbuf *op = g_hash_table_lookup(mem, old);
        if (op)
            mem_bytes -= pix_bytes(op);
        g_hash_table_remove(mem, old);
        g_free(old);
    }
}

/* ---- qué se puede miniaturizar -------------------------------------- */

static void
load_thumbnailers_from(const char *dir)
{
    GDir       *d = g_dir_open(dir, 0, NULL);
    const char *n;

    if (!d)
        return;
    while ((n = g_dir_read_name(d))) {
        GKeyFile *kf;
        char     *f, *exec, *tryexec, **types;
        int       i;

        if (!g_str_has_suffix(n, ".thumbnailer"))
            continue;
        f = g_build_filename(dir, n, NULL);
        kf = g_key_file_new();
        if (g_key_file_load_from_file(kf, f, G_KEY_FILE_NONE, NULL)) {
            exec = g_key_file_get_string(kf, "Thumbnailer Entry", "Exec", NULL);
            tryexec = g_key_file_get_string(kf, "Thumbnailer Entry", "TryExec", NULL);
            types = g_key_file_get_string_list(kf, "Thumbnailer Entry", "MimeType", NULL, NULL);
            if (exec && types) {
                char *found = tryexec ? g_find_program_in_path(tryexec) : g_strdup("");
                if (found)
                    for (i = 0; types[i]; i++)
                        if (*types[i] && !g_hash_table_contains(thumbnailers, types[i]))
                            g_hash_table_insert(thumbnailers, g_strdup(types[i]), g_strdup(exec));
                g_free(found);
            }
            g_free(exec);
            g_free(tryexec);
            g_strfreev(types);
        }
        g_key_file_free(kf);
        g_free(f);
    }
    g_dir_close(d);
}

void
thumbs_init(void)
{
    GSList *formats, *l;
    const char *const *sys;
    char   *d;
    int     i;

    if (pixbuf_mimes)
        return;
    pixbuf_mimes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    formats = gdk_pixbuf_get_formats();
    for (l = formats; l; l = l->next) {
        char **types = gdk_pixbuf_format_get_mime_types(l->data);
        if (gdk_pixbuf_format_is_disabled(l->data)) {
            g_strfreev(types);
            continue;
        }
        for (i = 0; types && types[i]; i++)
            g_hash_table_add(pixbuf_mimes, g_strdup(types[i]));
        g_strfreev(types);
    }
    g_slist_free(formats);
    /* los SVG pueden ser enormes de dibujar y suelen ser íconos: solo
     * con su generador (librsvg), en un proceso aparte */
    g_hash_table_remove(pixbuf_mimes, "image/svg+xml");

    thumbnailers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    d = g_build_filename(g_get_user_data_dir(), "thumbnailers", NULL);
    load_thumbnailers_from(d);
    g_free(d);
    for (sys = g_get_system_data_dirs(); *sys; sys++) {
        d = g_build_filename(*sys, "thumbnailers", NULL);
        load_thumbnailers_from(d);
        g_free(d);
    }
    cache_dir = g_build_filename(g_get_user_cache_dir(), "thumbnails", NULL);
    timeout_bin = g_find_program_in_path("timeout");
}

gboolean
thumbs_can(const char *mime, goffset size)
{
    if (!prefs.thumbnails || !mime || size <= 0)
        return FALSE;
    if (size > (goffset)prefs.thumb_max_mb * 1024 * 1024)
        return FALSE;
    return g_hash_table_contains(pixbuf_mimes, mime) || g_hash_table_contains(thumbnailers, mime);
}

/* ---- el trabajo, en el hilo ----------------------------------------- */

static char *
cache_path(const char *uri, const char *sub)
{
    char *md5 = g_compute_checksum_for_string(G_CHECKSUM_MD5, uri, -1);
    char *name = g_strconcat(md5, ".png", NULL);
    char *p = g_build_filename(cache_dir, sub, name, NULL);
    g_free(name);
    g_free(md5);
    return p;
}

/* Una miniatura guardada vale si es de este archivo y de esta versión. */
static GdkPixbuf *
load_cached(const char *file, const char *uri, gint64 mtime)
{
    GdkPixbuf  *p;
    const char *u, *m;

    if (!g_file_test(file, G_FILE_TEST_EXISTS))
        return NULL;
    p = gdk_pixbuf_new_from_file(file, NULL);
    if (!p)
        return NULL;
    u = gdk_pixbuf_get_option(p, "tEXt::Thumb::URI");
    m = gdk_pixbuf_get_option(p, "tEXt::Thumb::MTime");
    if (!u || !m || strcmp(u, uri) != 0 || g_ascii_strtoll(m, NULL, 10) != mtime) {
        g_object_unref(p);
        return NULL;
    }
    return p;
}

static void
save_cached(GdkPixbuf *p, const char *file, const char *uri, gint64 mtime, goffset size)
{
    char *dir = g_path_get_dirname(file);
    char *tmp = g_strdup_printf("%s.crowfiler-%u", file, g_random_int());
    char  mt[32], sz[32];

    g_mkdir_with_parents(dir, 0700);
    g_snprintf(mt, sizeof mt, "%" G_GINT64_FORMAT, mtime);
    g_snprintf(sz, sizeof sz, "%" G_GINT64_FORMAT, (gint64)size);
    if (gdk_pixbuf_save(p, tmp, "png", NULL, "tEXt::Thumb::URI", uri,
                        "tEXt::Thumb::MTime", mt, "tEXt::Thumb::Size", sz,
                        "tEXt::Software", CROW_NAME " " CROW_VERSION, NULL)) {
        g_chmod(tmp, 0600);
        if (g_rename(tmp, file) != 0)
            g_unlink(tmp);
    } else {
        g_unlink(tmp);
    }
    g_free(tmp);
    g_free(dir);
}

static GdkPixbuf *
from_image(const char *path, int max)
{
    int        w = 0, h = 0;
    GdkPixbuf *p, *o;

    if (!gdk_pixbuf_get_file_info(path, &w, &h))
        return NULL;
    /* sin agrandar las imágenes chicas */
    if (w > 0 && h > 0 && w <= max && h <= max)
        p = gdk_pixbuf_new_from_file(path, NULL);
    else
        p = gdk_pixbuf_new_from_file_at_scale(path, max, max, TRUE, NULL);
    if (!p)
        return NULL;
    o = gdk_pixbuf_apply_embedded_orientation(p);   /* fotos de celular */
    g_object_unref(p);
    return o;
}

static char *
expand_exec(const char *exec, const char *uri, const char *path, const char *out, int size)
{
    GString    *s = g_string_new(NULL);
    const char *c;
    char       *q;

    for (c = exec; *c; c++) {
        if (*c != '%' || !c[1]) {
            g_string_append_c(s, *c);
            continue;
        }
        c++;
        switch (*c) {
        case 'u': q = g_shell_quote(uri);  g_string_append(s, q); g_free(q); break;
        case 'i': q = g_shell_quote(path); g_string_append(s, q); g_free(q); break;
        case 'o': q = g_shell_quote(out);  g_string_append(s, q); g_free(q); break;
        case 's': g_string_append_printf(s, "%d", size); break;
        case '%': g_string_append_c(s, '%'); break;
        default:  break;
        }
    }
    return g_string_free(s, FALSE);
}

static GdkPixbuf *
from_thumbnailer(const char *exec, const char *uri, const char *path, int max)
{
    char      *out = g_build_filename(g_get_tmp_dir(), "crowfiler-thumb-XXXXXX.png", NULL);
    char      *cmd, **argv = NULL, **full;
    int        fd, status = -1, argc, i;
    GdkPixbuf *p = NULL;

    fd = g_mkstemp(out);
    if (fd < 0) {
        g_free(out);
        return NULL;
    }
    close(fd);
    cmd = expand_exec(exec, uri, path, out, max);
    if (g_shell_parse_argv(cmd, &argc, &argv, NULL)) {
        /* con "timeout 20" delante, un video roto no traba la cola */
        full = g_new0(char *, argc + 3);
        i = 0;
        if (timeout_bin) {
            full[i++] = timeout_bin;
            full[i++] = "20";
        }
        memcpy(full + i, argv, sizeof(char *) * argc);
        if (g_spawn_sync(NULL, full, NULL,
                         G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                         NULL, NULL, NULL, NULL, &status, NULL) && status == 0)
            p = gdk_pixbuf_new_from_file_at_scale(out, max, max, TRUE, NULL);
        g_free(full);
        g_strfreev(argv);
    }
    g_unlink(out);
    g_free(out);
    g_free(cmd);
    return p;
}

static void
make_thumb(ThumbJob *j)
{
    const char *sub = j->large ? "large" : "normal";
    int         max = j->large ? 256 : 128;
    char       *file = cache_path(j->uri, sub);
    char       *fail = cache_path(j->uri, "fail/" FAIL_DIR);
    const char *exec;
    GdkPixbuf  *p;

    j->result = load_cached(file, j->uri, j->mtime);
    if (!j->result && max == 128) {
        /* si ya está la grande, se achica (y viceversa no) */
        char *lf = cache_path(j->uri, "large");
        p = load_cached(lf, j->uri, j->mtime);
        if (p) {
            int w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p);
            double k = 128.0 / MAX(w, h);
            j->result = k < 1 ? gdk_pixbuf_scale_simple(p, MAX(1, (int)(w * k)),
                                                       MAX(1, (int)(h * k)), GDK_INTERP_BILINEAR)
                              : g_object_ref(p);
            g_object_unref(p);
        }
        g_free(lf);
    }
    if (j->result)
        goto out;
    p = load_cached(fail, j->uri, j->mtime);
    if (p) {   /* ya falló antes con esta versión del archivo */
        g_object_unref(p);
        j->failed = TRUE;
        goto out;
    }

    if (g_hash_table_contains(pixbuf_mimes, j->mime))
        j->result = from_image(j->path, max);
    if (!j->result && (exec = g_hash_table_lookup(thumbnailers, j->mime)))
        j->result = from_thumbnailer(exec, j->uri, j->path, max);

    if (j->result) {
        save_cached(j->result, file, j->uri, j->mtime, j->size);
    } else {
        /* se anota el fallo con un PNG de 1x1, como dice la especificación */
        GdkPixbuf *one = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 1, 1);
        gdk_pixbuf_fill(one, 0);
        save_cached(one, fail, j->uri, j->mtime, j->size);
        g_object_unref(one);
        j->failed = TRUE;
    }
out:
    g_free(file);
    g_free(fail);
}

static void
job_free(ThumbJob *j)
{
    g_object_unref(j->cancel);
    if (j->result)
        g_object_unref(j->result);
    g_free(j->name);
    g_free(j->path);
    g_free(j->uri);
    g_free(j->mime);
    g_free(j);
}

static gboolean
job_done_idle(gpointer data)
{
    ThumbJob *j = data;

    if (j->result)
        mem_store(j->uri, j->mtime, j->large, j->result);
    if (!g_cancellable_is_cancelled(j->cancel))
        j->done(j);
    job_free(j);
    return FALSE;
}

static gpointer
worker_main(gpointer data)
{
    for (;;) {
        ThumbJob *j;

        g_mutex_lock(&lock);
        while (g_queue_is_empty(&queue))
            g_cond_wait(&cond, &lock);
        j = g_queue_pop_tail(&queue);   /* lo más reciente primero */
        g_mutex_unlock(&lock);

        if (!g_cancellable_is_cancelled(j->cancel))
            make_thumb(j);
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, job_done_idle, j, NULL);
    }
    return NULL;
}

/* ---- pedidos, desde el hilo principal ------------------------------- */

void
thumbs_request(GCancellable *cancel, GFile *file, const char *name, const char *mime,
               gint64 mtime, goffset size, gboolean large, void (*done)(ThumbJob *))
{
    ThumbJob *j = g_new0(ThumbJob, 1);
    char     *path = g_file_get_path(file);

    if (!path) {   /* solo archivos locales */
        g_free(j);
        return;
    }
    /* la especificación pide no hacer miniaturas de las miniaturas */
    if (g_str_has_prefix(path, cache_dir)) {
        g_free(path);
        g_free(j);
        return;
    }
    j->cancel = g_object_ref(cancel);
    j->name = g_strdup(name);
    j->path = path;
    j->uri = g_file_get_uri(file);
    j->mime = g_strdup(mime);
    j->mtime = mtime;
    j->size = size;
    j->large = large;
    j->done = done;

    if (!worker)
        worker = g_thread_new("crowfiler-thumbs", worker_main, NULL);
    g_mutex_lock(&lock);
    g_queue_push_tail(&queue, j);
    g_cond_signal(&cond);
    g_mutex_unlock(&lock);
}

/* Saca de la cola lo que ya no hace falta (la pestaña cambió de carpeta
 * o se cerró). Lo que ya está en proceso termina y se descarta. */
void
thumbs_forget(GCancellable *cancel)
{
    GList *l, *next;

    g_mutex_lock(&lock);
    for (l = queue.head; l; l = next) {
        ThumbJob *j = l->data;
        next = l->next;
        if (j->cancel == cancel) {
            g_queue_delete_link(&queue, l);
            job_free(j);
        }
    }
    g_mutex_unlock(&lock);
}

/* ---- dibujo --------------------------------------------------------- */

/* La miniatura achicada al tamaño del ícono. Las fotos (sin transparencia)
 * llevan un marco fino y una sombra suave, como una foto sobre la mesa. */
GdkPixbuf *
thumbs_decorate(GdkPixbuf *src, int size)
{
    int        w = gdk_pixbuf_get_width(src), h = gdk_pixbuf_get_height(src);
    gboolean   photo = !gdk_pixbuf_get_has_alpha(src);
    int        pad = photo && size >= 32 ? 3 : 0;     /* marco 1 + sombra 2 */
    int        avail = size - pad;
    double     k = MIN(1.0, (double)avail / MAX(w, h));
    int        nw = MAX(1, (int)(w * k + 0.5)), nh = MAX(1, (int)(h * k + 0.5));
    GdkPixbuf *scaled, *out;

    scaled = gdk_pixbuf_scale_simple(src, nw, nh, GDK_INTERP_BILINEAR);
    if (!pad)
        return scaled;

    out = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, nw + pad, nh + pad);
    gdk_pixbuf_fill(out, 0x00000000);
    {
        /* sombra: rectángulo gris semitransparente corrido 2 px */
        GdkPixbuf *sh = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, nw + 1, nh + 1);
        gdk_pixbuf_fill(sh, 0x00000048);
        gdk_pixbuf_copy_area(sh, 0, 0, nw + 1, nh + 1, out, 2, 2);
        g_object_unref(sh);
    }
    {
        /* marco gris de 1 px */
        GdkPixbuf *fr = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, nw + 2, nh + 2);
        gdk_pixbuf_fill(fr, 0x6E7178FF);
        gdk_pixbuf_copy_area(fr, 0, 0, nw + 2, nh + 2, out, 0, 0);
        g_object_unref(fr);
    }
    gdk_pixbuf_copy_area(scaled, 0, 0, nw, nh, out, 1, 1);
    g_object_unref(scaled);
    return out;
}
