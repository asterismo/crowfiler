/* archive.c - comprimir y extraer, en segundo plano y con progreso
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * No hay un formato propio: se usan tar, gzip, xz, bzip2, zip, unzip y
 * 7z, que están en cualquier Linux (7z es opcional). Lo que agrega
 * CrowFiler es la manera de hacerlo:
 *
 *   - corre como cualquier otra tarea (jobs.c): la misma ventana de
 *     progreso, con pausa (SIGSTOP al grupo del proceso), cancelar y la
 *     pestaña con el resultado al terminar;
 *   - integridad: el comprimido se arma con un nombre oculto
 *     (".part-Fotos.tar.gz"), se prueba con gzip -t, xz -t, unzip -t o
 *     7z t, y recién entonces toma su nombre. Si algo falla, no queda
 *     ningún archivo a medias;
 *   - al extraer, todo va primero a una carpeta oculta en el destino; si
 *     adentro quedó una sola cosa, sube tal cual; si quedaron varias, la
 *     carpeta toma el nombre del comprimido. Nunca se mezcla con lo que
 *     ya había ni se pisa nada.
 *
 * Para mirar adentro de un comprimido sin extraerlo está "Abrir con
 * Xarchiver" (o el gestor que haya instalado).
 */
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <glib/gstdio.h>
#include "jobs-priv.h"

/* ---- formatos --------------------------------------------------------- */

typedef enum { FMT_TAR_GZ, FMT_TAR_XZ, FMT_TAR_BZ2, FMT_ZIP, FMT_7Z, N_FMTS } ArcFormat;

static const struct {
    const char *ext;
    const char *desc;     /* para el menú de formatos */
} fmts[N_FMTS] = {
    { ".tar.gz",  N_("the usual one on Linux") },
    { ".tar.xz",  N_("smaller, slower") },
    { ".tar.bz2", N_("older, for compatibility") },
    { ".zip",     N_("for Windows and Mac") },
    { ".7z",      N_("very small, with 7-Zip") },
};

/* qué hay al extraer, según el nombre */
typedef enum { K_NONE, K_TAR, K_SINGLE, K_ZIP, K_7Z } ArcKind;

static const struct {
    const char *ext;
    ArcKind     kind;
} known[] = {
    /* los dobles primero, así ".tar.gz" no se toma como ".gz" */
    { ".tar.gz", K_TAR }, { ".tar.xz", K_TAR }, { ".tar.bz2", K_TAR }, { ".tar.zst", K_TAR },
    { ".tgz", K_TAR }, { ".txz", K_TAR }, { ".tbz2", K_TAR }, { ".tbz", K_TAR },
    { ".tzst", K_TAR }, { ".tar", K_TAR },
    { ".gz", K_SINGLE }, { ".xz", K_SINGLE }, { ".bz2", K_SINGLE }, { ".zst", K_SINGLE },
    { ".zip", K_ZIP }, { ".7z", K_7Z }, { ".rar", K_7Z },
};

static mode_t saved_umask = 022;   /* se lee en el hilo principal */

static gboolean
have(const char *prog)
{
    char *p = g_find_program_in_path(prog);
    gboolean ok = p != NULL;
    g_free(p);
    return ok;
}

/* 7z, 7za o 7zz: el que haya (p7zip en Slackware viene de SlackBuilds.org) */
static const char *
seven_zip(void)
{
    static const char *found;
    static gboolean    looked;
    if (!looked) {
        const char *cands[] = { "7z", "7za", "7zz" };
        int i;
        looked = TRUE;
        for (i = 0; i < 3 && !found; i++)
            if (have(cands[i]))
                found = cands[i];
    }
    return found;
}

static gboolean
fmt_available(ArcFormat f)
{
    switch (f) {
    case FMT_TAR_GZ:  return have("tar") && have("gzip");
    case FMT_TAR_XZ:  return have("tar") && have("xz");
    case FMT_TAR_BZ2: return have("tar") && have("bzip2");
    case FMT_ZIP:     return have("zip");
    case FMT_7Z:      return seven_zip() != NULL;
    default:          return FALSE;
    }
}

static ArcKind
kind_of(const char *name, const char **ext)
{
    char    *low = g_utf8_strdown(name, -1);
    ArcKind  k = K_NONE;
    guint    i;

    for (i = 0; i < G_N_ELEMENTS(known); i++)
        if (g_str_has_suffix(low, known[i].ext) && strlen(low) > strlen(known[i].ext)) {
            k = known[i].kind;
            if (ext)
                *ext = known[i].ext;
            break;
        }
    g_free(low);
    return k;
}

/* "Fotos.tar.gz" -> "Fotos" */
static char *
stem_of(const char *name)
{
    const char *ext = NULL;
    if (kind_of(name, &ext) != K_NONE)
        return g_strndup(name, strlen(name) - strlen(ext));
    return g_strdup(name);
}

gboolean
archive_can_extract(GFile *f)
{
    char    *b = g_file_get_basename(f);
    char    *path = g_file_get_path(f);
    ArcKind  k = path ? kind_of(b, NULL) : K_NONE;
    gboolean ok;

    switch (k) {
    case K_TAR:    ok = have("tar"); break;
    case K_SINGLE: ok = TRUE; break;      /* se ve el programa al abrirlo */
    case K_ZIP:    ok = seven_zip() || have("unzip"); break;
    case K_7Z:     ok = seven_zip() != NULL; break;
    default:       ok = FALSE;
    }
    g_free(path);
    g_free(b);
    return ok;
}

/* Nombre libre en dir: "Fotos", "Fotos (2)", "Fotos (3)"…; a los archivos
 * se les respeta la extensión ("notas (2).txt"). */
static char *
unique_name(const char *dir, const char *name, gboolean is_dir)
{
    const char *dot = is_dir ? NULL : strrchr(name, '.');
    char       *stem = dot && dot != name ? g_strndup(name, dot - name) : g_strdup(name);
    const char *ext = dot && dot != name ? dot : "";
    char       *res = g_strdup(name);
    int         n;

    for (n = 2; n < 10000; n++) {
        char *p = g_build_filename(dir, res, NULL);
        gboolean taken = g_file_test(p, G_FILE_TEST_EXISTS) || g_file_test(p, G_FILE_TEST_IS_SYMLINK);
        g_free(p);
        if (!taken)
            break;
        g_free(res);
        res = g_strdup_printf("%s (%d)%s", stem, n, ext);
    }
    g_free(stem);
    return res;
}

/* ---- correr un programa, con pausa y avance ---------------------------- */

typedef enum { P_NONE, P_TAR, P_DOTS, P_PCT, P_LINES, P_FEED } Progress;

typedef struct {
    Job      *j;
    Progress  mode;
    guint64   lines, lines_total;
    GString  *part_out, *part_err;   /* renglón a medias */
    GString  *err;                   /* lo último que dijo el programa */
} Run;

static void
set_done(Job *j, goffset done)
{
    g_mutex_lock(&j->lock);
    j->bytes_done = MIN(done, j->bytes_total);
    j->cur_done = 0;
    g_mutex_unlock(&j->lock);
}

static void
keep_err(Run *r, const char *line)
{
    if (!*line)
        return;
    if (r->err->len)
        g_string_append_c(r->err, '\n');
    g_string_append(r->err, line);
    if (r->err->len > 1500)   /* alcanza con lo último */
        g_string_erase(r->err, 0, r->err->len - 1500);
}

static void
on_line(Run *r, const char *line, gboolean is_err)
{
    guint64 n;
    char    rest;

    if (r->mode == P_TAR && is_err && sscanf(line, "tar: %" G_GUINT64_FORMAT "%c", &n, &rest) == 1) {
        set_done(r->j, (goffset)n * 10240);   /* registros de 10 KiB */
        return;
    }
    if (r->mode == P_LINES && !is_err) {
        r->lines++;
        if (r->lines_total)
            set_done(r->j, (goffset)((double)r->j->bytes_total * r->lines / r->lines_total));
        return;
    }
    if (is_err)
        keep_err(r, line);
}

static void
on_data(Run *r, const char *buf, gssize n, gboolean is_err)
{
    GString *part = is_err ? r->part_err : r->part_out;
    gssize   i;

    for (i = 0; i < n; i++) {
        char c = buf[i];
        if (r->mode == P_DOTS && !is_err && c == '.') {   /* zip -dg -ds 1m: un punto por MiB */
            r->lines++;
            set_done(r->j, (goffset)r->lines * 1048576);
            continue;
        }
        if (r->mode == P_PCT && !is_err && c == '%') {    /* 7z -bsp1: "  42% 3 + archivo" */
            gsize k = part->len;
            while (k > 0 && g_ascii_isdigit(part->str[k - 1]))
                k--;
            if (k < part->len)
                set_done(r->j, (goffset)(r->j->bytes_total * (atoi(part->str + k) / 100.0)));
            g_string_truncate(part, 0);
            continue;
        }
        if (c == '\n' || c == '\r' || c == '\b') {
            if (c != '\b' && part->len)
                on_line(r, part->str, is_err);
            g_string_truncate(part, 0);
            continue;
        }
        if (part->len < 4096)
            g_string_append_c(part, c);
    }
}

static void
child_setup(gpointer data)
{
    /* su propio grupo: la pausa y el cancelar llegan también a los hijos
     * (tar -z corre gzip aparte) */
    setpgid(0, 0);
    signal(SIGPIPE, SIG_DFL);
    if (!GPOINTER_TO_INT(data)) {   /* sin entrada: que nunca se quede esperando una contraseña */
        int fd = open("/dev/null", O_RDONLY);
        if (fd >= 0) {
            dup2(fd, 0);
            close(fd);
        }
    }
}

static void
nonblock(int fd)
{
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC);
}

/* Corre argv en cwd. Si feed no es NULL, le pasa ese archivo por la
 * entrada estándar (así el avance es exacto: lo que ya se leyó). */
static gboolean
run_child(Run *r, char **argv, const char *cwd, const char *feed)
{
    Job     *j = r->j;
    GPid     pid;
    int      in = -1, out = -1, err = -1, ffd = -1, status = 0;
    GError  *e = NULL;
    char   **envp = g_get_environ();
    static char buf[65536];
    char     rbuf[8192];
    gsize    blen = 0, boff = 0;
    goffset  fed = 0;
    gboolean stopped = FALSE, killed = FALSE, feed_eof = FALSE, spawned = FALSE;

    r->part_out = g_string_new(NULL);
    r->part_err = g_string_new(NULL);
    if (!g_environ_getenv(envp, "XZ_OPT"))
        envp = g_environ_setenv(envp, "XZ_OPT", "-T0", TRUE);   /* xz con todos los núcleos */
    if (feed && (ffd = open(feed, O_RDONLY | O_CLOEXEC)) < 0) {
        keep_err(r, g_strerror(errno));
        goto out;
    }
    if (!g_spawn_async_with_pipes(cwd, argv, envp, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD,
                                  child_setup, GINT_TO_POINTER(feed != NULL), &pid,
                                  feed ? &in : NULL, &out, &err, &e)) {
        keep_err(r, e->message);
        g_error_free(e);
        if (ffd >= 0)
            close(ffd);
        goto out;
    }
    spawned = TRUE;
    nonblock(out);
    nonblock(err);
    if (in >= 0)
        nonblock(in);

    while (out >= 0 || err >= 0) {
        struct pollfd p[3];
        int      n = 0, io = -1, oo = -1, eo = -1, k;
        gboolean paused;

        g_mutex_lock(&j->lock);
        paused = j->paused;
        g_mutex_unlock(&j->lock);
        if (g_cancellable_is_cancelled(j->cancel) && !killed) {
            kill(-pid, SIGTERM);
            kill(-pid, SIGCONT);
            killed = TRUE;
            if (in >= 0) {
                close(in);
                in = -1;
            }
        } else if (!killed && paused != stopped) {
            kill(-pid, paused ? SIGSTOP : SIGCONT);
            stopped = paused;
        }

        if (in >= 0 && !stopped && boff == blen && !feed_eof) {
            gssize got = read(ffd, buf, sizeof buf);
            if (got > 0) {
                blen = got;
                boff = 0;
            } else {
                if (got < 0)
                    keep_err(r, g_strerror(errno));
                feed_eof = TRUE;
            }
        }
        if (in >= 0 && boff == blen && feed_eof) {
            close(in);   /* fin del archivo: el programa termina solo */
            in = -1;
        }
        if (out >= 0) { p[n].fd = out; p[n].events = POLLIN; p[n].revents = 0; oo = n++; }
        if (err >= 0) { p[n].fd = err; p[n].events = POLLIN; p[n].revents = 0; eo = n++; }
        if (in >= 0 && !stopped && boff < blen) {
            p[n].fd = in; p[n].events = POLLOUT; p[n].revents = 0; io = n++;
        }
        if (poll(p, n, 200) < 0 && errno != EINTR)
            break;

        if (io >= 0 && p[io].revents) {
            gssize w = write(in, buf + boff, blen - boff);
            if (w > 0) {
                boff += w;
                fed += w;
                set_done(j, fed);
            } else if (w < 0 && errno != EAGAIN && errno != EINTR) {
                close(in);   /* el programa ya no lee (terminó con error) */
                in = -1;
            }
        }
        for (k = 0; k < 2; k++) {
            int  idx = k ? eo : oo;
            int *fd = k ? &err : &out;
            if (idx >= 0 && p[idx].revents) {
                gssize got = read(*fd, rbuf, sizeof rbuf);
                if (got > 0)
                    on_data(r, rbuf, got, k == 1);
                else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
                    close(*fd);
                    *fd = -1;
                }
            }
        }
    }
    if (r->part_err->len)
        on_line(r, r->part_err->str, TRUE);
    if (in >= 0)
        close(in);
    if (ffd >= 0)
        close(ffd);
    if (stopped && !killed)
        kill(-pid, SIGCONT);
    waitpid(pid, &status, 0);
    g_spawn_close_pid(pid);
    if (!killed && !(WIFEXITED(status) && WEXITSTATUS(status) == 0) && !r->err->len) {
        char *m = g_strdup_printf(_("“%s” ended with an error."), argv[0]);
        keep_err(r, m);
        g_free(m);
    }
out:
    g_strfreev(envp);
    g_string_free(r->part_out, TRUE);
    g_string_free(r->part_err, TRUE);
    return spawned && !killed && WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
           !g_cancellable_is_cancelled(j->cancel);
}

static void
remove_tree(const char *path)
{
    char *argv[] = { "rm", "-rf", "--", (char *)path, NULL };
    g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                 G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL, NULL, NULL);
}

static void
fail(Job *j, Run *r)
{
    if (g_cancellable_is_cancelled(j->cancel))
        return;
    note_error(j, r->err->len ? r->err->str : _("Unknown error."));
}

static void
add_created(Job *j, const char *name)
{
    g_mutex_lock(&j->lock);
    j->created = g_list_append(j->created, g_strdup(name));
    g_mutex_unlock(&j->lock);
}

static void
set_current_name(Job *j, const char *name)
{
    g_mutex_lock(&j->lock);
    g_free(j->current);
    j->current = g_filename_display_name(name);
    g_mutex_unlock(&j->lock);
}

/* ---- comprimir ---------------------------------------------------------- */

static void
compress_run(Job *j)
{
    char      *dir = g_file_get_path(j->dest);
    char      *tmp_name = g_strconcat(".part-", j->arc_name, NULL);
    char      *tmp = g_build_filename(dir, tmp_name, NULL);
    char      *final = g_build_filename(dir, j->arc_name, NULL);
    const char *sz = seven_zip();
    GPtrArray *argv = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *test = g_ptr_array_new_with_free_func(g_free);
    Run        r = { j, P_NONE, 0, 0, NULL, NULL, g_string_new(NULL) };
    GList     *l;
    gboolean   ok;

#define A(v, s) g_ptr_array_add((v), g_strdup(s))
    set_current_name(j, j->arc_name);
    g_unlink(tmp);   /* uno viejo, de una vez que se cortó la luz */
    switch (j->arc_fmt) {
    case FMT_TAR_GZ: case FMT_TAR_XZ: case FMT_TAR_BZ2:
        A(argv, "tar"); A(argv, "-c");
        A(argv, j->arc_fmt == FMT_TAR_GZ ? "-z" : j->arc_fmt == FMT_TAR_XZ ? "-J" : "-j");
        A(argv, "-f"); A(argv, tmp);
        A(argv, "--checkpoint=100"); A(argv, "--checkpoint-action=echo=%u");
        A(argv, "--");
        r.mode = P_TAR;
        A(test, j->arc_fmt == FMT_TAR_GZ ? "gzip" : j->arc_fmt == FMT_TAR_XZ ? "xz" : "bzip2");
        A(test, "-t"); A(test, "--"); A(test, tmp);
        break;
    case FMT_ZIP:
        A(argv, "zip"); A(argv, "-r"); A(argv, "-y"); A(argv, "-q");
        A(argv, "-dg"); A(argv, "-ds"); A(argv, "1m");
        A(argv, tmp); A(argv, "--");
        r.mode = P_DOTS;
        if (have("unzip")) {
            A(test, "unzip"); A(test, "-tqq"); A(test, tmp);
        } else {
            A(test, "zip"); A(test, "-T"); A(test, tmp);
        }
        break;
    case FMT_7Z:
        A(argv, sz ? sz : "7z"); A(argv, "a"); A(argv, "-t7z"); A(argv, "-bsp1"); A(argv, "-bb0");
        A(argv, "-bso0"); A(argv, "-snl"); A(argv, tmp); A(argv, "--");
        r.mode = P_PCT;
        A(test, sz ? sz : "7z"); A(test, "t"); A(test, "-bso0"); A(test, "-bsp0"); A(test, tmp);
        break;
    }
    for (l = j->sources; l; l = l->next)
        g_ptr_array_add(argv, g_file_get_basename(l->data));
    g_ptr_array_add(argv, NULL);
    g_ptr_array_add(test, NULL);
#undef A

    ok = run_child(&r, (char **)argv->pdata, dir, NULL);
    if (ok) {
        Run t = { j, P_NONE, 0, 0, NULL, NULL, r.err };
        set_done(j, j->bytes_total);
        g_mutex_lock(&j->lock);
        j->verifying = TRUE;
        g_mutex_unlock(&j->lock);
        ok = run_child(&t, (char **)test->pdata, dir, NULL);
        g_mutex_lock(&j->lock);
        j->verifying = FALSE;
        g_mutex_unlock(&j->lock);
    }
    if (ok && g_rename(tmp, final) == 0) {
        add_created(j, j->arc_name);
    } else {
        if (ok)
            keep_err(&r, g_strerror(errno));
        g_unlink(tmp);
        fail(j, &r);
    }
    g_string_free(r.err, TRUE);
    g_ptr_array_free(argv, TRUE);
    g_ptr_array_free(test, TRUE);
    g_free(final);
    g_free(tmp);
    g_free(tmp_name);
    g_free(dir);
}

/* ---- extraer -------------------------------------------------------------- */

/* Por el contenido, no por el nombre: un .tgz puede ser un .tar.xz */
static const char *
magic_tool(const char *path, const char **tar_flag)
{
    unsigned char m[6] = { 0 };
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    const char *tool = NULL, *flag = NULL;

    if (fd >= 0) {
        if (read(fd, m, sizeof m) > 0) {
            if (m[0] == 0x1f && m[1] == 0x8b)                          { tool = "gzip";  flag = "-z"; }
            else if (!memcmp(m, "\xfd" "7zXZ", 5))                     { tool = "xz";    flag = "-J"; }
            else if (m[0] == 'B' && m[1] == 'Z' && m[2] == 'h')        { tool = "bzip2"; flag = "-j"; }
            else if (m[0] == 0x28 && m[1] == 0xb5 && m[2] == 0x2f && m[3] == 0xfd)
                                                                       { tool = "zstd";  flag = "--zstd"; }
        }
        close(fd);
    }
    if (tar_flag)
        *tar_flag = flag;
    return tool;
}

static guint64
zip_entries(const char *path)
{
    char   *argv[] = { "unzip", "-Z1", (char *)path, NULL };
    char   *outp = NULL;
    guint64 n = 0;
    if (g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                     NULL, NULL, &outp, NULL, NULL, NULL) && outp) {
        char *c;
        for (c = outp; *c; c++)
            n += *c == '\n';
    }
    g_free(outp);
    return n;
}

static void
extract_run(Job *j)
{
    GFile      *arc = j->sources->data;
    char       *path = g_file_get_path(arc);
    char       *dir = g_file_get_path(j->dest);
    char       *base = g_file_get_basename(arc);
    char       *stem = stem_of(base);
    char       *tmp = g_build_filename(dir, ".part-XXXXXX", NULL);
    const char *sz = seven_zip();
    const char *flag = NULL, *tool;
    GPtrArray  *argv = g_ptr_array_new_with_free_func(g_free);
    Run         r = { j, P_FEED, 0, 0, NULL, NULL, g_string_new(NULL) };
    const char *feed = NULL;
    gboolean    ok = FALSE;

#define A(s) g_ptr_array_add(argv, g_strdup(s))
    set_current_name(j, base);
    if (!path || !dir || !g_mkdtemp(tmp)) {
        keep_err(&r, g_strerror(errno));
        fail(j, &r);
        goto out;
    }
    switch (kind_of(base, NULL)) {
    case K_TAR:
        tool = magic_tool(path, &flag);
        A("tar"); A("-x"); A("-f"); A("-");
        if (flag)
            A(flag);
        A("--no-same-owner");
        feed = path;
        if (tool && !have(tool)) {
            keep_err(&r, tool);
            goto missing;
        }
        break;
    case K_SINGLE: {
        char *outp = g_build_filename(tmp, stem, NULL);
        tool = magic_tool(path, NULL);
        if (!tool || !have(tool)) {
            keep_err(&r, tool ? tool : base);
            g_free(outp);
            goto missing;
        }
        A("sh"); A("-c"); A("exec \"$0\" -dc > \"$1\""); A(tool); g_ptr_array_add(argv, outp);
        feed = path;
        break;
    }
    case K_ZIP:
        if (sz) {
            A(sz); A("x"); A("-bsp1"); A("-bb0"); A("-bso0"); A("-y"); A("-p");
            g_ptr_array_add(argv, g_strconcat("-o", tmp, NULL)); A("--"); A(path);
            r.mode = P_PCT;
        } else {
            A("unzip"); A("-o"); A(path); A("-d"); A(tmp);
            r.mode = P_LINES;
            r.lines_total = zip_entries(path);
        }
        break;
    case K_7Z:
        if (!sz) {
            keep_err(&r, "7z");
            goto missing;
        }
        A(sz); A("x"); A("-bsp1"); A("-bb0"); A("-bso0"); A("-y"); A("-p");
        g_ptr_array_add(argv, g_strconcat("-o", tmp, NULL)); A("--"); A(path);
        r.mode = P_PCT;
        break;
    default:
        keep_err(&r, _("This kind of file can't be extracted."));
        remove_tree(tmp);
        fail(j, &r);
        goto out;
    }
    g_ptr_array_add(argv, NULL);
#undef A
    ok = run_child(&r, (char **)argv->pdata, tmp, feed);

    if (ok) {
        /* qué quedó: una sola cosa sube tal cual; varias, en una carpeta */
        GDir       *d = g_dir_open(tmp, 0, NULL);
        const char *e, *only = NULL;
        int         n = 0;
        char       *first = NULL;

        while (d && (e = g_dir_read_name(d))) {
            if (!n)
                first = g_strdup(e);
            n++;
        }
        if (d)
            g_dir_close(d);
        only = n == 1 ? first : NULL;
        if (n == 0) {
            keep_err(&r, _("The archive is empty."));
            ok = FALSE;
        } else if (only) {
            char    *src = g_build_filename(tmp, only, NULL);
            gboolean is_dir = g_file_test(src, G_FILE_TEST_IS_DIR) && !g_file_test(src, G_FILE_TEST_IS_SYMLINK);
            char    *name = unique_name(dir, only, is_dir);
            char    *dst = g_build_filename(dir, name, NULL);
            if (g_rename(src, dst) == 0)
                add_created(j, name);
            else {
                keep_err(&r, g_strerror(errno));
                ok = FALSE;
            }
            g_free(dst);
            g_free(name);
            g_free(src);
        } else {
            char *name = unique_name(dir, stem, TRUE);
            char *dst = g_build_filename(dir, name, NULL);
            g_chmod(tmp, 0777 & ~saved_umask);   /* mkdtemp la hace 0700 */
            if (g_rename(tmp, dst) == 0)
                add_created(j, name);
            else {
                keep_err(&r, g_strerror(errno));
                ok = FALSE;
            }
            g_free(dst);
            g_free(name);
        }
        g_free(first);
    }
    if (!ok)
        fail(j, &r);
    if (g_file_test(tmp, G_FILE_TEST_IS_DIR))
        remove_tree(tmp);   /* vacía si salió bien; con lo que haya, si no */
    goto out;

missing:
    {
        char *m = g_strdup_printf(_("To extract it, install “%s”."), r.err->str);
        g_string_assign(r.err, m);
        g_free(m);
        remove_tree(tmp);
        fail(j, &r);
    }
out:
    g_string_free(r.err, TRUE);
    g_ptr_array_free(argv, TRUE);
    g_free(tmp);
    g_free(stem);
    g_free(base);
    g_free(dir);
    g_free(path);
}

void
archive_run(Job *j)
{
    if (j->kind == JOB_COMPRESS)
        compress_run(j);
    else
        extract_run(j);
}

/* ---- hilo principal: diálogos ------------------------------------------ */

static GtkWidget *name_entry;

static void
on_format_changed(GtkComboBox *c, int *last)
{
    int         f = gtk_combo_box_get_active(c);
    const char *text = gtk_entry_get_text(GTK_ENTRY(name_entry));
    char       *stem;

    if (f < 0 || f == *last)
        return;
    stem = g_str_has_suffix(text, fmts[*last].ext)
         ? g_strndup(text, strlen(text) - strlen(fmts[*last].ext)) : g_strdup(text);
    {
        char *n = g_strconcat(stem, fmts[f].ext, NULL);
        gtk_entry_set_text(GTK_ENTRY(name_entry), n);
        g_free(n);
    }
    gtk_editable_select_region(GTK_EDITABLE(name_entry), 0, g_utf8_strlen(stem, -1));
    g_free(stem);
    *last = f;
}

static gboolean
confirm_replace(GtkWindow *parent, const char *name)
{
    GtkWidget *d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                          GTK_BUTTONS_NONE, _("“%s” already exists. Replace it?"), name);
    int r;
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s",
        _("The old file is replaced only when the new archive is complete and checked."));
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           _("_Replace"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    gtk_window_set_title(GTK_WINDOW(d), CROW_NAME);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_ACCEPT;
}

void
archive_compress_dialog(GtkWindow *parent, GFile *dir, GList *files)
{
    GtkWidget *d, *table, *lbl, *combo, *hint, *content, *img, *hb;
    char      *dpath = g_file_get_path(dir), *stem, *s, *dname;
    int        last, i, first_ok = -1;

    if (!files)
        return;
    if (!dpath) {
        error_dialog(parent, _("Can't compress here"),
                     _("Archives can only be made in local folders."));
        return;
    }

    /* nombre propuesto: el del elemento (sin extensión si es un archivo),
     * o el de la carpeta si son varios */
    if (!files->next) {
        char *b = g_file_get_basename(files->data);
        if (g_file_query_file_type(files->data, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL)
            == G_FILE_TYPE_DIRECTORY) {
            stem = b;
        } else {
            const char *dot = strrchr(b, '.');
            stem = dot && dot != b ? g_strndup(b, dot - b) : g_strdup(b);
            g_free(b);
        }
    } else {
        stem = g_file_get_basename(dir);
        if (!stem || !strcmp(stem, "/")) {
            g_free(stem);
            stem = g_strdup(_("archive"));
        }
    }
    dname = g_filename_display_name(stem);
    g_free(stem);

    last = CLAMP(prefs.archive_format, 0, N_FMTS - 1);
    if (!fmt_available(last))
        last = FMT_TAR_GZ;

    d = gtk_dialog_new_with_buttons(_("Compress"), parent,
                                    GTK_DIALOG_MODAL | GTK_DIALOG_NO_SEPARATOR,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, NULL);
    {
        GtkWidget *b = gtk_dialog_add_button(GTK_DIALOG(d), _("_Compress"), GTK_RESPONSE_ACCEPT);
        gtk_button_set_image(GTK_BUTTON(b),
                             gtk_image_new_from_icon_name("package-x-generic", GTK_ICON_SIZE_BUTTON));
    }
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    gtk_window_set_resizable(GTK_WINDOW(d), FALSE);
    content = gtk_dialog_get_content_area(GTK_DIALOG(d));

    hb = gtk_hbox_new(FALSE, 12);
    gtk_container_set_border_width(GTK_CONTAINER(hb), 8);
    img = gtk_image_new_from_icon_name("package-x-generic", GTK_ICON_SIZE_DIALOG);
    gtk_misc_set_alignment(GTK_MISC(img), 0.5, 0);
    gtk_box_pack_start(GTK_BOX(hb), img, FALSE, FALSE, 0);

    table = gtk_table_new(3, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(table), 6);
    gtk_table_set_col_spacings(GTK_TABLE(table), 8);
    {
        int   n = g_list_length(files);
        char *m = g_strdup_printf(ngettext("Compress %d item into a new archive",
                                           "Compress %d items into a new archive", n), n);
        char *mk = g_markup_printf_escaped("<b>%s</b>", m);
        lbl = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(lbl), mk);
        gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
        gtk_table_attach(GTK_TABLE(table), lbl, 0, 2, 0, 1, GTK_FILL, GTK_FILL, 0, 4);
        g_free(mk);
        g_free(m);
    }
    lbl = gtk_label_new_with_mnemonic(_("_Name:"));
    gtk_misc_set_alignment(GTK_MISC(lbl), 1, 0.5);
    name_entry = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(name_entry), TRUE);
    gtk_entry_set_width_chars(GTK_ENTRY(name_entry), 34);
    gtk_label_set_mnemonic_widget(GTK_LABEL(lbl), name_entry);
    gtk_table_attach(GTK_TABLE(table), lbl, 0, 1, 1, 2, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(table), name_entry, 1, 2, 1, 2, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);

    lbl = gtk_label_new_with_mnemonic(_("_Format:"));
    gtk_misc_set_alignment(GTK_MISC(lbl), 1, 0.5);
    combo = gtk_combo_box_new_text();
    for (i = 0; i < N_FMTS; i++) {
        char *t = g_strdup_printf("%s — %s", fmts[i].ext, _(fmts[i].desc));
        gtk_combo_box_append_text(GTK_COMBO_BOX(combo), t);
        g_free(t);
    }
    gtk_label_set_mnemonic_widget(GTK_LABEL(lbl), combo);
    gtk_table_attach(GTK_TABLE(table), lbl, 0, 1, 2, 3, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(table), combo, 1, 2, 2, 3, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
    gtk_box_pack_start(GTK_BOX(hb), table, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(content), hb, FALSE, FALSE, 0);

    hint = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(hint), 0, 0.5);
    gtk_misc_set_padding(GTK_MISC(hint), 8, 0);
    for (i = 0; i < N_FMTS; i++)
        if (fmt_available(i) && first_ok < 0)
            first_ok = i;
    if (!fmt_available(FMT_7Z)) {
        char *mk = g_markup_printf_escaped("<small>%s</small>",
            _("For .7z, install p7zip (7z)."));
        gtk_label_set_markup(GTK_LABEL(hint), mk);
        g_free(mk);
        gtk_box_pack_start(GTK_BOX(content), hint, FALSE, FALSE, 4);
    }

    s = g_strconcat(dname, fmts[last].ext, NULL);
    gtk_entry_set_text(GTK_ENTRY(name_entry), s);
    g_free(s);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), last);
    g_signal_connect(combo, "changed", G_CALLBACK(on_format_changed), &last);
    gtk_widget_show_all(d);
    gtk_widget_grab_focus(name_entry);
    gtk_editable_select_region(GTK_EDITABLE(name_entry), 0, g_utf8_strlen(dname, -1));

    while (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        const char *name = gtk_entry_get_text(GTK_ENTRY(name_entry));
        int         f = gtk_combo_box_get_active(GTK_COMBO_BOX(combo));
        char       *fname, *full;

        if (!*name || strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, "..")) {
            error_dialog(GTK_WINDOW(d), _("That name can't be used"),
                         _("Type a name without “/”."));
            continue;
        }
        if (!fmt_available(f)) {
            char *m = g_strdup_printf(_("To make %s archives, install the program that makes them "
                                        "(tar, gzip, xz, bzip2, zip or 7z)."), fmts[f].ext);
            error_dialog(GTK_WINDOW(d), _("This format isn't available"), m);
            g_free(m);
            continue;
        }
        if (!g_str_has_suffix(name, fmts[f].ext)) {
            s = g_strconcat(name, fmts[f].ext, NULL);
            gtk_entry_set_text(GTK_ENTRY(name_entry), s);
            g_free(s);
            name = gtk_entry_get_text(GTK_ENTRY(name_entry));
        }
        fname = g_filename_from_utf8(name, -1, NULL, NULL, NULL);
        full = g_build_filename(dpath, fname ? fname : name, NULL);
        if (g_file_test(full, G_FILE_TEST_EXISTS) && !confirm_replace(GTK_WINDOW(d), name)) {
            g_free(full);
            g_free(fname);
            continue;
        }
        prefs.archive_format = f;
        prefs_save();
        job_start_archive(parent, JOB_COMPRESS, files, dir, f, fname ? fname : name);
        g_free(full);
        g_free(fname);
        break;
    }
    gtk_widget_destroy(d);
    name_entry = NULL;
    g_free(dname);
    g_free(dpath);
}

/* Cada comprimido es una tarea aparte: así se puede pausar o cancelar
 * uno sin tocar los demás. */
void
archive_extract(GtkWindow *parent, GList *archives, GFile *dest)
{
    GList *l;
    char  *dpath = g_file_get_path(dest);

    if (!dpath) {
        error_dialog(parent, _("Can't extract here"),
                     _("Archives can only be extracted into local folders."));
        return;
    }
    g_free(dpath);
    saved_umask = umask(022);
    umask(saved_umask);
    for (l = archives; l; l = l->next) {
        GList one = { l->data, NULL, NULL };
        if (archive_can_extract(l->data))
            job_start_archive(parent, JOB_EXTRACT, &one, dest, 0, NULL);
    }
}

void
archive_extract_to_dialog(GtkWindow *parent, GList *archives, GFile *start)
{
    GtkWidget *d = gtk_file_chooser_dialog_new(_("Extract To"), parent,
                                               GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                               GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                               _("_Extract"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    gtk_file_chooser_set_create_folders(GTK_FILE_CHOOSER(d), TRUE);
    gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(d), TRUE);
    if (start)
        gtk_file_chooser_set_current_folder_file(GTK_FILE_CHOOSER(d), start, NULL);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        GFile *dest = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(d));
        gtk_widget_destroy(d);
        if (dest) {
            archive_extract(parent, archives, dest);
            g_object_unref(dest);
        }
        return;
    }
    gtk_widget_destroy(d);
}

/* ---- el gestor de comprimidos del sistema --------------------------------- */

static const struct { const char *bin, *name; } managers[] = {
    { "xarchiver", "Xarchiver" }, { "engrampa", "Engrampa" },
    { "file-roller", "File Roller" }, { "ark", "Ark" },
};

static int
manager_index(void)
{
    static int idx = -2;
    guint i;
    if (idx == -2) {
        idx = -1;
        for (i = 0; i < G_N_ELEMENTS(managers) && idx < 0; i++)
            if (have(managers[i].bin))
                idx = i;
    }
    return idx;
}

const char *
archive_manager_name(void)
{
    int i = manager_index();
    return i < 0 ? NULL : managers[i].name;
}

void
archive_open_in_manager(GtkWindow *parent, GList *files)
{
    int        i = manager_index();
    GPtrArray *argv;
    GList     *l;
    GError    *err = NULL;

    if (i < 0 || !files)
        return;
    for (l = files; l; l = l->next) {   /* uno por comprimido, como al abrir */
        char *p = g_file_get_path(l->data);
        if (!p)
            continue;
        argv = g_ptr_array_new();
        g_ptr_array_add(argv, (char *)managers[i].bin);
        g_ptr_array_add(argv, p);
        g_ptr_array_add(argv, NULL);
        if (!g_spawn_async(NULL, (char **)argv->pdata, NULL, G_SPAWN_SEARCH_PATH,
                           NULL, NULL, NULL, &err)) {
            error_dialog(parent, _("Could not open the archive"), err->message);
            g_clear_error(&err);
        }
        g_ptr_array_free(argv, TRUE);
        g_free(p);
    }
}
