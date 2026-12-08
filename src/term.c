/* term.c - la terminal de abajo (F4) y la terminal externa (Ctrl+Alt+T)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Con vte2 (VTE 0.28, la última para GTK2; en Slackware viene de
 * SlackBuilds.org, en Debian/Ubuntu es libvte-dev) es una terminal de
 * verdad dentro de la ventana, que sigue a la carpeta de la pestaña: al
 * cambiar de carpeta, si la terminal está esperando un comando, se le
 * escribe un "cd". Y al revés: si en la terminal se hace "cd", la
 * pestaña va a esa carpeta (se mira /proc/PID/cwd).
 *
 * Sin vte2 se usa un xterm metido en la ventana (xterm -into), sin
 * dependencias nuevas. Ahí la terminal no se puede escribir desde
 * afuera: sigue a la pestaña solo hacia un lado (de la terminal a los
 * archivos) y arranca en la carpeta de la pestaña.
 */
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include "crowfiler.h"
#ifdef HAVE_VTE
#include <vte/vte.h>
#endif

/* colores Tango, como las terminales de GNOME 2 y XFCE */
static const char *fg_color = "#d3d7cf", *bg_color = "#2e3436";
#ifdef HAVE_VTE
static const char *palette_hex[16] = {
    "#2e3436", "#cc0000", "#4e9a06", "#c4a000", "#3465a4", "#75507b", "#06989a", "#d3d7cf",
    "#555753", "#ef2929", "#8ae234", "#fce94f", "#729fcf", "#ad7fa8", "#34e2e2", "#eeeeec",
};
#endif

#ifdef HAVE_VTE
static char *
shell_path(void)
{
    const char *sh = g_getenv("SHELL");
    if (sh && *sh && g_file_test(sh, G_FILE_TEST_IS_EXECUTABLE))
        return g_strdup(sh);
    return g_strdup("/bin/sh");
}
#endif

/* el directorio local de la pestaña, o la carpeta personal */
static char *
start_dir(CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    char    *p = t ? g_file_get_path(t->dir) : NULL;
    return p ? p : g_strdup(g_get_home_dir());
}

/* ---- ¿está la terminal esperando un comando? -------------------------- */

static char *
proc_cwd(GPid pid)
{
    char *link = g_strdup_printf("/proc/%d/cwd", (int)pid);
    char *res = g_file_read_link(link, NULL);
    g_free(link);
    return res;
}

/* El shell está "libre" si es el proceso de primer plano de su terminal:
 * no hay ningún programa corriendo (un editor, un make…). Se mira el
 * campo tpgid de /proc/PID/stat, que vale también para el xterm. */
static gboolean
shell_idle(GPid pid)
{
    char    *path = g_strdup_printf("/proc/%d/stat", (int)pid), *data = NULL, *p;
    gboolean idle = FALSE;
    int      i;
    long     pgrp = 0, tpgid = 0;

    if (g_file_get_contents(path, &data, NULL, NULL) && (p = strrchr(data, ')'))) {
        /* después del nombre: estado ppid pgrp session tty_nr tpgid */
        p += 2;
        for (i = 0; i < 6 && p; i++) {
            if (i == 2)
                pgrp = strtol(p, NULL, 10);
            if (i == 5)
                tpgid = strtol(p, NULL, 10);
            p = strchr(p, ' ');
            if (p)
                p++;
        }
        idle = pgrp > 0 && pgrp == tpgid;
    }
    g_free(data);
    g_free(path);
    return idle;
}

/* El shell del xterm: el hijo de xterm (se busca en /proc). */
static GPid
child_of(GPid parent)
{
    GDir       *d = g_dir_open("/proc", 0, NULL);
    const char *e;
    GPid        found = 0;

    while (d && !found && (e = g_dir_read_name(d))) {
        char *path, *data = NULL, *p;
        if (!g_ascii_isdigit(*e))
            continue;
        path = g_strdup_printf("/proc/%s/stat", e);
        if (g_file_get_contents(path, &data, NULL, NULL) && (p = strrchr(data, ')'))) {
            long ppid = 0;
            if (sscanf(p + 2, "%*c %ld", &ppid) == 1 && ppid == parent)
                found = atoi(e);
        }
        g_free(data);
        g_free(path);
    }
    if (d)
        g_dir_close(d);
    return found;
}

/* ---- armar y desarmar ---------------------------------------------------- */

static void term_gone(CrowWindow *w);

static gboolean
poll_cwd(gpointer data)
{
    CrowWindow *w = data;
    GPid        sh = w->term_shell;
    char       *cwd;

    if (!sh && w->term_pid)   /* xterm: todavía no se conocía su shell */
        sh = w->term_shell = child_of(w->term_pid);
    if (!sh)
        return TRUE;
    cwd = proc_cwd(sh);
    if (!cwd) {
        if (!w->term_is_vte && kill(w->term_pid, 0) != 0)
            term_gone(w);   /* se cerró el xterm (exit) */
        return w->term != NULL;
    }
    if (w->term_dir && strcmp(cwd, w->term_dir) != 0) {
        if (g_get_monotonic_time() < w->term_expect_until) {
            /* todavía no hizo el "cd" que le escribimos: esperar */
        } else if (shell_idle(sh)) {
            CrowTab *t = crow_window_current_tab(w);
            GFile   *f = g_file_new_for_path(cwd);
            g_free(w->term_dir);
            w->term_dir = g_strdup(cwd);
            if (t && !g_file_equal(t->dir, f))
                crow_window_go(w, f, FALSE);   /* "cd" en la terminal: la pestaña va atrás */
            g_object_unref(f);
        }
    } else if (!w->term_dir) {
        w->term_dir = g_strdup(cwd);
    }
    g_free(cwd);
    return TRUE;
}

/* Se cerró el shell (exit, Ctrl+D): se esconde la terminal. */
static void
term_gone(CrowWindow *w)
{
    if (w->term_poll) {
        g_source_remove(w->term_poll);
        w->term_poll = 0;
    }
    if (w->term) {
        GList *kids = gtk_container_get_children(GTK_CONTAINER(w->term_box)), *l;
        w->term = NULL;
        for (l = kids; l; l = l->next)
            gtk_widget_destroy(l->data);
        g_list_free(kids);
    }
    if (w->term_pid && !w->term_is_vte)
        kill(w->term_pid, SIGTERM);
    if (w->term_pid)
        g_spawn_close_pid(w->term_pid);
    w->term_pid = w->term_shell = 0;
    g_free(w->term_dir);
    w->term_dir = NULL;
    if (gtk_widget_get_visible(w->term_box)) {
        prefs.terminal_height = MAX(60, w->term_box->allocation.height);
        gtk_widget_hide(w->term_box);
    }
    prefs.terminal = FALSE;
    crow_window_terminal_shown(w, FALSE);
    if (!gtk_widget_get_visible(w->win))
        return;
    {
        CrowTab *t = crow_window_current_tab(w);
        if (t)
            tab_focus(t);
    }
}

#ifdef HAVE_VTE
static void
on_child_exited(VteTerminal *vt, CrowWindow *w)
{
    term_gone(w);
}

static gboolean
build_vte(CrowWindow *w, const char *dir)
{
    GtkWidget *vt = vte_terminal_new(), *sb, *hb;
    char      *sh = shell_path();
    char      *argv[] = { sh, NULL };
    GdkColor   fg, bg, pal[16];
    GError    *err = NULL;
    int        i;

    gdk_color_parse(fg_color, &fg);
    gdk_color_parse(bg_color, &bg);
    for (i = 0; i < 16; i++)
        gdk_color_parse(palette_hex[i], &pal[i]);
    vte_terminal_set_colors(VTE_TERMINAL(vt), &fg, &bg, pal, 16);
    vte_terminal_set_font_from_string(VTE_TERMINAL(vt), prefs.terminal_font);
    vte_terminal_set_scrollback_lines(VTE_TERMINAL(vt), 5000);
    vte_terminal_set_audible_bell(VTE_TERMINAL(vt), FALSE);
    vte_terminal_set_size(VTE_TERMINAL(vt), 80, 5);   /* que no pida altura de más */

    if (!vte_terminal_fork_command_full(VTE_TERMINAL(vt), VTE_PTY_DEFAULT, dir, argv, NULL,
                                        G_SPAWN_SEARCH_PATH, NULL, NULL, &w->term_pid, &err)) {
        error_dialog(GTK_WINDOW(w->win), _("Could not start the terminal"), err->message);
        g_error_free(err);
        gtk_widget_destroy(vt);
        g_free(sh);
        return FALSE;
    }
    g_free(sh);
    w->term_shell = w->term_pid;
    w->term_is_vte = TRUE;
    g_signal_connect(vt, "child-exited", G_CALLBACK(on_child_exited), w);

    hb = gtk_hbox_new(FALSE, 0);
    sb = gtk_vscrollbar_new(vte_terminal_get_adjustment(VTE_TERMINAL(vt)));
    gtk_box_pack_start(GTK_BOX(hb), vt, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hb), sb, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w->term_box), hb);
    gtk_widget_show_all(hb);
    w->term = vt;
    return TRUE;
}
#endif

#ifndef HAVE_VTE
static gboolean
on_plug_removed(GtkSocket *s, CrowWindow *w)
{
    term_gone(w);
    return TRUE;
}

static gboolean
build_xterm(CrowWindow *w, const char *dir)
{
    GtkWidget  *sock = gtk_socket_new();
    char       *xterm = g_find_program_in_path("xterm"), *xid, *fa, *fs;
    PangoFontDescription *fd = pango_font_description_from_string(prefs.terminal_font);
    GError     *err = NULL;
    char       *argv[20];
    int         n = 0, size;

    if (!xterm) {
        error_dialog(GTK_WINDOW(w->win), _("There's no terminal to show"),
                     _("Install xterm, or compile CrowFiler with vte2 (VTE 0.28 for GTK2) "
                       "for a built-in terminal."));
        gtk_widget_destroy(sock);
        pango_font_description_free(fd);
        return FALSE;
    }
    gtk_widget_set_can_focus(sock, TRUE);
    gtk_container_add(GTK_CONTAINER(w->term_box), sock);
    gtk_widget_show(sock);
    gtk_widget_realize(sock);
    size = pango_font_description_get_size(fd) / PANGO_SCALE;
    xid = g_strdup_printf("%lu", (unsigned long)gtk_socket_get_id(GTK_SOCKET(sock)));
    fa = g_strdup(pango_font_description_get_family(fd) ? pango_font_description_get_family(fd) : "Monospace");
    fs = g_strdup_printf("%d", size > 0 ? size : 10);
    argv[n++] = xterm;
    argv[n++] = "-into";      argv[n++] = xid;
    argv[n++] = "-fa";        argv[n++] = fa;
    argv[n++] = "-fs";        argv[n++] = fs;
    argv[n++] = "-bg";        argv[n++] = (char *)bg_color;
    argv[n++] = "-fg";        argv[n++] = (char *)fg_color;
    argv[n++] = "-sb";        argv[n++] = "-rightbar";
    argv[n++] = "-sl";        argv[n++] = "5000";
    argv[n++] = "-xrm";       argv[n++] = "XTerm*selectToClipboard: true";
    argv[n] = NULL;
    if (!g_spawn_async(dir, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &w->term_pid, &err)) {
        error_dialog(GTK_WINDOW(w->win), _("Could not start the terminal"), err->message);
        g_error_free(err);
        gtk_widget_destroy(sock);
        w->term_pid = 0;
    } else {
        w->term_is_vte = FALSE;
        w->term_shell = 0;   /* se averigua después: el hijo del xterm */
        w->term = sock;
        g_signal_connect(sock, "plug-removed", G_CALLBACK(on_plug_removed), w);
    }
    pango_font_description_free(fd);
    g_free(fs);
    g_free(fa);
    g_free(xid);
    g_free(xterm);
    return w->term != NULL;
}
#endif

/* Mostrar (creándola si hace falta) y darle el foco. */
static void
term_show(CrowWindow *w)
{
    if (!w->term) {
        char    *dir = start_dir(w);
        gboolean ok;
        int      total;

        gtk_widget_show(w->term_box);
        /* la altura de la vez anterior */
        total = w->vpaned->allocation.height;
        if (total > 100)
            gtk_paned_set_position(GTK_PANED(w->vpaned), MAX(80, total - prefs.terminal_height));
#ifdef HAVE_VTE
        ok = build_vte(w, dir);
#else
        ok = build_xterm(w, dir);
#endif
        if (!ok) {
            gtk_widget_hide(w->term_box);
            g_free(dir);
            crow_window_terminal_shown(w, FALSE);
            return;
        }
        g_free(w->term_dir);
        w->term_dir = dir;
        w->term_poll = g_timeout_add(700, poll_cwd, w);
    }
    gtk_widget_show(w->term_box);
    prefs.terminal = TRUE;
    crow_window_terminal_shown(w, TRUE);
    gtk_widget_grab_focus(w->term);
}

static void
term_hide(CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    if (gtk_widget_get_visible(w->term_box))
        prefs.terminal_height = MAX(60, w->term_box->allocation.height);
    gtk_widget_hide(w->term_box);   /* el shell sigue vivo: al volver, está igual */
    prefs.terminal = FALSE;
    crow_window_terminal_shown(w, FALSE);
    if (t)
        tab_focus(t);
}

gboolean
term_has_focus(CrowWindow *w)
{
    GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(w->win));
    return w->term && f && (f == w->term || gtk_widget_is_ancestor(f, w->term_box));
}

/* F4: si no está, aparece; si está pero el foco está en los archivos, va
 * a la terminal; si ya se está escribiendo en ella, se esconde. */
void
term_toggle(CrowWindow *w)
{
    if (!gtk_widget_get_visible(w->term_box) || !w->term)
        term_show(w);
    else if (!w->term_is_vte)
        term_hide(w);   /* con xterm, el foco no se puede saber bien: F4 muestra y esconde */
    else if (!term_has_focus(w))
        gtk_widget_grab_focus(w->term);
    else
        term_hide(w);
}

/* Desde el menú (casilla de Ver → Terminal): mostrar o esconder. */
void
term_set_visible(CrowWindow *w, gboolean on)
{
    if (on && !(w->term && gtk_widget_get_visible(w->term_box)))
        term_show(w);
    else if (!on && gtk_widget_get_visible(w->term_box))
        term_hide(w);
}

/* La pestaña cambió de carpeta: si el shell espera un comando, "cd". */
void
term_follow(CrowWindow *w, GFile *dir)
{
#ifdef HAVE_VTE
    char *path, *q, *cmd;

    if (!w->term || !w->term_is_vte || !dir)
        return;
    path = g_file_get_path(dir);
    if (!path || (w->term_dir && !strcmp(path, w->term_dir)) || !shell_idle(w->term_pid)) {
        g_free(path);
        return;
    }
    q = g_shell_quote(path);
    /* Ctrl+E Ctrl+U borran lo que hubiera a medio escribir (como Dolphin);
     * el espacio adelante lo deja fuera del historial en bash */
    cmd = g_strdup_printf("\005\025 cd -- %s\n", q);
    vte_terminal_feed_child(VTE_TERMINAL(w->term), cmd, strlen(cmd));
    g_free(w->term_dir);
    w->term_dir = path;
    w->term_expect_until = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
    g_free(cmd);
    g_free(q);
#else
    (void)w;
    (void)dir;
#endif
}

/* Teclas con el foco en la terminal: todas son de la terminal (Ctrl+C
 * corta un programa, no copia archivos), menos F4 y copiar/pegar con
 * Ctrl+Mayús+C / Ctrl+Mayús+V. */
gboolean
term_key(CrowWindow *w, GdkEventKey *ev)
{
    guint mods = ev->state & gtk_accelerator_get_default_mod_mask();

    if (!term_has_focus(w))
        return FALSE;
    if (ev->keyval == GDK_F4 && mods == 0) {
        term_toggle(w);
        return TRUE;
    }
#ifdef HAVE_VTE
    if (w->term_is_vte && mods == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) {
        if (ev->keyval == GDK_C || ev->keyval == GDK_c) {
            vte_terminal_copy_clipboard(VTE_TERMINAL(w->term));
            return TRUE;
        }
        if (ev->keyval == GDK_V || ev->keyval == GDK_v) {
            vte_terminal_paste_clipboard(VTE_TERMINAL(w->term));
            return TRUE;
        }
    }
#endif
    gtk_window_propagate_key_event(GTK_WINDOW(w->win), ev);
    return TRUE;
}

void
term_destroy(CrowWindow *w)
{
    if (w->term_poll) {
        g_source_remove(w->term_poll);
        w->term_poll = 0;
    }
    if (w->term_pid) {
        kill(w->term_pid, w->term_is_vte ? SIGHUP : SIGTERM);
        g_spawn_close_pid(w->term_pid);
    }
    w->term_pid = 0;
    w->term = NULL;
    g_free(w->term_dir);
    w->term_dir = NULL;
}

/* ---- terminal externa (Ctrl+Alt+T) ---------------------------------------- */

void
term_open_external(GtkWindow *parent, GFile *dir)
{
    static const char *cands[] = {
        "x-terminal-emulator", "xfce4-terminal", "mate-terminal", "lxterminal",
        "gnome-terminal", "konsole", "terminator", "urxvt", "rxvt", "xterm",
    };
    char   *path = dir ? g_file_get_path(dir) : NULL;
    char  **argv = NULL;
    GError *err = NULL;
    guint   i;

    if (!path)
        path = g_strdup(g_get_home_dir());
    if (prefs.terminal_cmd && *prefs.terminal_cmd) {
        if (!g_shell_parse_argv(prefs.terminal_cmd, NULL, &argv, &err)) {
            error_dialog(parent, _("Could not open the terminal"), err->message);
            g_clear_error(&err);
        }
    } else {
        for (i = 0; i < G_N_ELEMENTS(cands) && !argv; i++) {
            char *p = g_find_program_in_path(cands[i]);
            if (p) {
                argv = g_new0(char *, 2);
                argv[0] = p;
            }
        }
        if (!argv)
            error_dialog(parent, _("Could not open the terminal"),
                         _("No terminal program was found. Set one in “terminal_command” "
                           "in ~/.config/crowfiler/crowfiler.conf."));
    }
    if (argv && !g_spawn_async(path, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &err)) {
        error_dialog(parent, _("Could not open the terminal"), err->message);
        g_error_free(err);
    }
    g_strfreev(argv);
    g_free(path);
}
