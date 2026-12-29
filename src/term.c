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
 * archivos) y arranca en la carpeta de la pestaña. xterm no habla XEmbed,
 * así que el foco del teclado se maneja a mano: un clic en el xterm (o F4)
 * le da el foco de X, y cuando el foco de GTK vuelve a los archivos, se lo
 * devuelve a la ventana. Los clics se ven con XInput2 (eventos "raw" de
 * la raíz, que llegan a todos sin quitárselos a nadie): un agarre pasivo
 * sobre el xterm no sirve, porque el del gestor de ventanas lo tapa.
 *
 * Los colores del texto y del fondo y la letra (familia, estilo y tamaño)
 * se eligen en Ver → Apariencia de la terminal.
 */
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/stat.h>
#include <glib/gstdio.h>
#include "crowfiler.h"
#ifdef HAVE_VTE
#include <vte/vte.h>
#else
#include <gdk/gdkx.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <X11/extensions/XInput2.h>
#endif

#define DEFAULT_FG "#d3d7cf"   /* Tango, como las terminales de GNOME 2 y XFCE */
#define DEFAULT_BG "#2e3436"

/* los colores elegidos, o los de siempre si están mal escritos */
static void
term_colors(GdkColor *fg, GdkColor *bg)
{
    if (!prefs.terminal_fg || !gdk_color_parse(prefs.terminal_fg, fg))
        gdk_color_parse(DEFAULT_FG, fg);
    if (!prefs.terminal_bg || !gdk_color_parse(prefs.terminal_bg, bg))
        gdk_color_parse(DEFAULT_BG, bg);
}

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
#ifndef HAVE_VTE
static void xterm_focus(CrowWindow *w, Time when, gboolean click);
static void xterm_unfocus(CrowWindow *w);
static void xterm_key(CrowWindow *w, KeySym ks, unsigned int state);
static GSList *xterms;   /* ventanas con un xterm adentro */
static gboolean refocus_idle(gpointer data);
#endif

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
    w->term_xfocus = FALSE;
#ifndef HAVE_VTE
    xterms = g_slist_remove(xterms, w);
#endif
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

/* ---- copiar y pegar: los botones al costado de la terminal ------------- */

/* Después de un botón, el teclado sigue en la terminal. */
static void
term_back(CrowWindow *w)
{
#ifdef HAVE_VTE
    gtk_widget_grab_focus(w->term);
#else
    xterm_focus(w, CurrentTime, FALSE);
#endif
}

/* Lo seleccionado en la terminal, al portapapeles (CLIPBOARD). */
static void
on_term_copy(GtkButton *b, CrowWindow *w)
{
    if (!w->term)
        return;
#ifdef HAVE_VTE
    vte_terminal_copy_clipboard(VTE_TERMINAL(w->term));
#else
    {   /* lo seleccionado en xterm es la selección PRIMARY */
        char *t = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_PRIMARY));
        if (t)
            gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), t, -1);
        g_free(t);
    }
#endif
    term_back(w);
}

/* Pegar el portapapeles (lo copiado con Ctrl+C en otra aplicación). */
static void
on_term_paste(GtkButton *b, CrowWindow *w)
{
    if (!w->term)
        return;
#ifdef HAVE_VTE
    vte_terminal_paste_clipboard(VTE_TERMINAL(w->term));
#else
    xterm_key(w, XK_v, ControlMask | ShiftMask);   /* insert-selection(CLIPBOARD) */
#endif
    term_back(w);
}

/* Pegar la selección (lo último marcado con el mouse, como el botón del
 * medio). */
static void
on_term_paste_sel(GtkButton *b, CrowWindow *w)
{
    if (!w->term)
        return;
#ifdef HAVE_VTE
    vte_terminal_paste_primary(VTE_TERMINAL(w->term));
#else
    xterm_key(w, XK_Insert, ShiftMask);   /* insert-selection(PRIMARY) */
#endif
    term_back(w);
}

static GtkWidget *
term_button(const char *stock, const char *tip, GCallback cb, CrowWindow *w)
{
    GtkWidget *b = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    gtk_widget_set_can_focus(b, FALSE);
    gtk_container_add(GTK_CONTAINER(b), gtk_image_new_from_stock(stock, GTK_ICON_SIZE_SMALL_TOOLBAR));
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, w);
    return b;
}

/* La terminal con su columna de botones a la derecha. */
static void
term_pack(CrowWindow *w, GtkWidget *term)
{
    GtkWidget *hb = gtk_hbox_new(FALSE, 0), *vb = gtk_vbox_new(FALSE, 0);

    gtk_box_pack_start(GTK_BOX(vb), term_button(GTK_STOCK_COPY,
        _("Copy the selected text to the clipboard (Ctrl+Shift+C)"), G_CALLBACK(on_term_copy), w),
        FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), term_button(GTK_STOCK_PASTE,
        _("Paste the clipboard (Ctrl+Shift+V)"), G_CALLBACK(on_term_paste), w), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), term_button(GTK_STOCK_SELECT_ALL,
        _("Paste the selection: the last text marked with the mouse, like the middle button "
          "(Shift+Insert)"), G_CALLBACK(on_term_paste_sel), w), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), term, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hb), vb, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w->term_box), hb);
    gtk_widget_show_all(hb);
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

    term_colors(&fg, &bg);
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
    term_pack(w, hb);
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

/* ---- el foco del teclado con xterm ---- */

static Window
plug_xid(CrowWindow *w)
{
    GdkWindow *pw = w->term && GTK_IS_SOCKET(w->term) ? gtk_socket_get_plug_window(GTK_SOCKET(w->term)) : NULL;
    return pw ? GDK_WINDOW_XID(pw) : None;
}

/* ¿El foco de X está en esta ventana (en ella o en algo de adentro, como
 * el xterm)? Si está en otra aplicación, CrowFiler no lo toca nunca. */
static gboolean
focus_is_ours(CrowWindow *w)
{
    Display     *d;
    Window       f, top, root, parent, *kids;
    int          revert;
    unsigned int n;
    gboolean     ours = FALSE;

    if (!w->win->window)
        return FALSE;
    d = GDK_WINDOW_XDISPLAY(w->win->window);
    top = GDK_WINDOW_XID(w->win->window);
    gdk_error_trap_push();
    XGetInputFocus(d, &f, &revert);
    while (f != None && f != PointerRoot) {
        if (f == top) {
            ours = TRUE;
            break;
        }
        kids = NULL;
        if (!XQueryTree(d, f, &root, &parent, &kids, &n))
            break;
        if (kids)
            XFree(kids);
        if (f == root)
            break;
        f = parent;
    }
    gdk_error_trap_pop();
    return ours;
}

/* El teclado, al xterm (como hace un gestor de ventanas con un clic).
 * Con click, porque el usuario hizo clic en el xterm; si no, solo si el
 * foco ya es de esta ventana: si no lo es, queda anotado y el xterm lo
 * recibe cuando la ventana vuelva a estar activa. */
static void
xterm_focus(CrowWindow *w, Time when, gboolean click)
{
    Window x = plug_xid(w);

    if (!x || !gtk_widget_get_visible(w->term_box))
        return;
    w->term_xfocus = TRUE;   /* antes de grab_focus: así set-focus no lo devuelve */
    if (gtk_window_get_focus(GTK_WINDOW(w->win)) != w->term)
        gtk_widget_grab_focus(w->term);
    if (!click && !focus_is_ours(w))
        return;
    gdk_error_trap_push();
    XSetInputFocus(GDK_WINDOW_XDISPLAY(w->win->window), x, RevertToParent, when);
    XSync(GDK_WINDOW_XDISPLAY(w->win->window), False);
    gdk_error_trap_pop();
}

/* El teclado, de vuelta a la ventana (a los archivos); si el foco ya
 * está en otra aplicación, se deja donde está. */
static void
xterm_unfocus(CrowWindow *w)
{
    if (!w->term_xfocus || !w->win->window)
        return;
    w->term_xfocus = FALSE;
    if (!focus_is_ours(w))
        return;
    gdk_error_trap_push();
    XSetInputFocus(GDK_WINDOW_XDISPLAY(w->win->window), GDK_WINDOW_XID(w->win->window),
                   RevertToParent, CurrentTime);
    XSync(GDK_WINDOW_XDISPLAY(w->win->window), False);
    gdk_error_trap_pop();
}

/* La máscara del modificador AltGr (ISO_Level3_Shift), casi siempre Mod5. */
static unsigned int
altgr_mask(Display *d)
{
    XModifierKeymap *mm = XGetModifierMapping(d);
    KeyCode          kc = XKeysymToKeycode(d, XK_ISO_Level3_Shift);
    unsigned int     mask = Mod5Mask;
    int              m, k;

    for (m = 0; mm && kc && m < 8; m++)
        for (k = 0; k < mm->max_keypermod; k++)
            if (mm->modifiermap[m * mm->max_keypermod + k] == kc)
                mask = 1u << m;
    if (mm)
        XFreeModifiermap(mm);
    return mask;
}

/* El archivo por el que el shell del xterm lee una carpeta que no se
 * puede teclear: en una carpeta solo del usuario y con nombre ASCII. */
static char *
cd_file(void)
{
    const char *bases[] = { g_get_user_runtime_dir(), g_get_tmp_dir() };
    guint       i;

    for (i = 0; i < G_N_ELEMENTS(bases); i++) {
        char       *dir = g_strdup_printf("%s/crowfiler-%u", bases[i], (unsigned)getuid());
        char       *file = g_strdup_printf("%s/cd-%d", dir, (int)getpid());
        const char *c;
        GStatBuf    st;
        gboolean    ascii = TRUE;

        for (c = file; *c; c++)
            if ((unsigned char)*c < 0x20 || (unsigned char)*c >= 0x7f)
                ascii = FALSE;
        g_mkdir(dir, 0700);
        if (ascii && g_lstat(dir, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == getuid() &&
            !(st.st_mode & 077)) {
            g_free(dir);
            return file;
        }
        g_free(dir);
        g_free(file);
    }
    return NULL;
}

/* Escribirle texto ASCII al xterm como si fueran teclas (el xterm se abre
 * con allowSendEvents). Primero se busca la tecla de cada letra en el
 * teclado actual; si alguna no está, no se manda nada y da FALSE. */
static gboolean
xterm_type(CrowWindow *w, const char *text)
{
    Display     *d;
    Window       x = plug_xid(w);
    guint        n = strlen(text), i;
    KeyCode     *codes;
    unsigned int *states, altgr;
    gboolean     ok = TRUE;

    if (!x || !n)
        return FALSE;
    d = GDK_WINDOW_XDISPLAY(w->win->window);
    altgr = altgr_mask(d);
    codes = g_new0(KeyCode, n);
    states = g_new0(unsigned int, n);
    for (i = 0; i < n && ok; i++) {
        unsigned char c = text[i];
        KeySym        ks;
        int           lvl;

        if (c == '\n')
            ks = XK_Return;
        else if (c >= 1 && c <= 26) {   /* Ctrl+letra */
            ks = XK_a + c - 1;
            states[i] = ControlMask;
        } else if (c >= 0x20 && c < 0x7f)
            ks = c;   /* en ASCII, el keysym es el mismo carácter */
        else {
            ok = FALSE;
            break;
        }
        codes[i] = XKeysymToKeycode(d, ks);
        if (!codes[i]) {
            ok = FALSE;
            break;
        }
        for (lvl = 0; lvl < 4; lvl++)
            if (XkbKeycodeToKeysym(d, codes[i], 0, lvl) == ks)
                break;
        if (lvl == 4) {
            ok = FALSE;
            break;
        }
        states[i] |= (lvl & 1 ? ShiftMask : 0) | (lvl & 2 ? altgr : 0);
    }
    gdk_error_trap_push();
    for (i = 0; ok && i < n; i++) {
        XKeyEvent e = { 0 };
        e.type = KeyPress;
        e.display = d;
        e.window = x;
        e.root = DefaultRootWindow(d);
        e.time = CurrentTime;
        e.x = e.y = e.x_root = e.y_root = 1;
        e.state = states[i];
        e.keycode = codes[i];
        e.same_screen = True;
        XSendEvent(d, x, True, KeyPressMask, (XEvent *)&e);
        e.type = KeyRelease;
        XSendEvent(d, x, True, KeyReleaseMask, (XEvent *)&e);
    }
    XSync(d, False);
    gdk_error_trap_pop();
    g_free(codes);
    g_free(states);
    return ok;
}

/* Una tecla con modificadores, al xterm (para sus atajos de pegar). */
static void
xterm_key(CrowWindow *w, KeySym ks, unsigned int state)
{
    Display  *d;
    Window    x = plug_xid(w);
    XKeyEvent e = { 0 };

    if (!x)
        return;
    d = GDK_WINDOW_XDISPLAY(w->win->window);
    e.display = d;
    e.window = x;
    e.root = DefaultRootWindow(d);
    e.time = CurrentTime;
    e.x = e.y = e.x_root = e.y_root = 1;
    e.state = state;
    e.keycode = XKeysymToKeycode(d, ks);
    e.same_screen = True;
    if (!e.keycode)
        return;
    gdk_error_trap_push();
    e.type = KeyPress;
    XSendEvent(d, x, True, KeyPressMask, (XEvent *)&e);
    e.type = KeyRelease;
    XSendEvent(d, x, True, KeyReleaseMask, (XEvent *)&e);
    XSync(d, False);
    gdk_error_trap_pop();
}

static gboolean
map_focus_idle(gpointer data)
{
    CrowWindow *w = data;
    Window      x = plug_xid(w);
    XWindowAttributes at;

    if (!w->term || !x || !gtk_widget_get_visible(w->term_box))
        return FALSE;
    gdk_error_trap_push();
    if (!XGetWindowAttributes(GDK_WINDOW_XDISPLAY(w->win->window), x, &at) || at.map_state != IsViewable) {
        gdk_error_trap_pop();
        return TRUE;   /* todavía no se ve: probar de nuevo */
    }
    gdk_error_trap_pop();
    xterm_focus(w, CurrentTime, FALSE);
    return FALSE;
}

static int     xi_opcode = -1;

/* ¿El clic cayó en el xterm de esta ventana? Se baja desde la raíz por
 * las ventanas que están de verdad bajo el puntero: si hay otra
 * aplicación (u otra ventana de CrowFiler) encima, no es el xterm,
 * aunque las coordenadas coincidan. */
static gboolean
pointer_in_xterm(CrowWindow *w)
{
    Display     *d;
    Window       x = plug_xid(w), cur, root, child;
    int          rx, ry, wx, wy, depth = 0;
    unsigned int mask;
    gboolean     in = FALSE;

    if (!x || !gtk_widget_get_visible(w->term_box) || !gtk_widget_get_mapped(w->term))
        return FALSE;
    d = GDK_WINDOW_XDISPLAY(w->win->window);
    cur = DefaultRootWindow(d);
    gdk_error_trap_push();
    while (depth++ < 32 && XQueryPointer(d, cur, &root, &child, &rx, &ry, &wx, &wy, &mask) &&
           child != None) {
        if (child == x) {
            in = TRUE;
            break;
        }
        cur = child;
    }
    gdk_error_trap_pop();
    return in;
}

/* Todos los eventos de X pasan por acá: un clic (raw, XInput2) sobre un
 * xterm le da el foco; F4 (agarrado en el xterm) esconde la terminal. */
static GdkFilterReturn
xterm_filter(GdkXEvent *gx, GdkEvent *ev, gpointer data)
{
    XEvent *e = gx;
    GSList *l;

    if (e->type == GenericEvent && e->xcookie.extension == xi_opcode &&
        e->xcookie.evtype == XI_RawButtonPress) {
        for (l = xterms; l; l = l->next)
            if (pointer_in_xterm(l->data))
                xterm_focus(l->data, CurrentTime, TRUE);
        return GDK_FILTER_CONTINUE;
    }
    /* el gestor de ventanas le dio el foco a la ventana (y se lo sacó al
     * xterm) estando la terminal en uso: GDK no avisa, porque para él la
     * ventana nunca lo perdió */
    if (e->type == FocusIn && e->xfocus.mode == NotifyNormal && e->xfocus.detail == NotifyInferior)
        for (l = xterms; l; l = l->next) {
            CrowWindow *w = l->data;
            if (w->term_xfocus && w->win->window && e->xfocus.window == GDK_WINDOW_XID(w->win->window))
                g_idle_add(refocus_idle, w);
        }
    if (e->type == KeyPress)
        for (l = xterms; l; l = l->next) {
            CrowWindow *w = l->data;
            Window      x = plug_xid(w);
            if (x && e->xkey.window == x) {
                if (e->xkey.state & ShiftMask)
                    term_go_here(w);   /* Mayús+F4: a la carpeta de la pestaña */
                else
                    term_toggle(w);
                return GDK_FILTER_REMOVE;
            }
        }
    return GDK_FILTER_CONTINUE;
}

static void
xi_setup(Display *d)
{
    int            ev, err, major = 2, minor = 0;
    XIEventMask    m;
    unsigned char  bits[XIMaskLen(XI_LASTEVENT)] = { 0 };

    if (xi_opcode != -1)
        return;
    xi_opcode = -2;   /* intentado: sin XInput2, el foco llega con la primera tecla */
    if (!XQueryExtension(d, "XInputExtension", &xi_opcode, &ev, &err) ||
        XIQueryVersion(d, &major, &minor) != Success) {
        xi_opcode = -2;
        return;
    }
    XISetMask(bits, XI_RawButtonPress);
    m.deviceid = XIAllMasterDevices;
    m.mask_len = sizeof bits;
    m.mask = bits;
    XISelectEvents(d, DefaultRootWindow(d), &m, 1);
    gdk_window_add_filter(NULL, xterm_filter, NULL);
}

static void
on_plug_added(GtkSocket *s, CrowWindow *w)
{
    GdkWindow   *pw = gtk_socket_get_plug_window(s);
    Display     *d;
    Window       x;
    KeyCode      f4;
    unsigned int locks[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };   /* Bloq Mayús, Bloq Num */
    guint        i;

    if (!pw)
        return;
    d = GDK_WINDOW_XDISPLAY(pw);
    x = GDK_WINDOW_XID(pw);
    f4 = XKeysymToKeycode(d, XK_F4);
    gdk_error_trap_push();
    xi_setup(d);
    for (i = 0; f4 && i < G_N_ELEMENTS(locks); i++) {
        XGrabKey(d, f4, locks[i], x, False, GrabModeAsync, GrabModeAsync);
        XGrabKey(d, f4, locks[i] | ShiftMask, x, False, GrabModeAsync, GrabModeAsync);
    }
    XSync(d, False);
    gdk_error_trap_pop();
    if (xi_opcode < 0)   /* sin XInput2: igual hace falta ver F4 */
        gdk_window_add_filter(NULL, xterm_filter, NULL);
    if (!g_slist_find(xterms, w))
        xterms = g_slist_prepend(xterms, w);
    g_timeout_add(40, map_focus_idle, w);   /* recién abierta con F4: a escribir (cuando ya se ve) */
}

/* xterm -fa: "Familia:bold:italic" (fontconfig) */
static char *
xterm_face(PangoFontDescription *fd)
{
    const char *fam = pango_font_description_get_family(fd);
    return g_strdup_printf("%s%s%s", fam ? fam : "Monospace",
                           pango_font_description_get_weight(fd) >= PANGO_WEIGHT_BOLD ? ":bold" : "",
                           pango_font_description_get_style(fd) != PANGO_STYLE_NORMAL ? ":italic" : "");
}

static gboolean
build_xterm(CrowWindow *w, const char *dir)
{
    GtkWidget  *sock = gtk_socket_new();
    char       *xterm = g_find_program_in_path("xterm"), *xid, *fa, *fs, fgs[8], bgs[8];
    GdkColor    fg, bg;
    PangoFontDescription *fd = pango_font_description_from_string(prefs.terminal_font);
    GError     *err = NULL;
    char       *argv[32];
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
    term_pack(w, sock);
    gtk_widget_realize(sock);
    size = pango_font_description_get_size(fd) / PANGO_SCALE;
    xid = g_strdup_printf("%lu", (unsigned long)gtk_socket_get_id(GTK_SOCKET(sock)));
    fa = xterm_face(fd);
    fs = g_strdup_printf("%d", size > 0 ? size : 10);
    term_colors(&fg, &bg);
    g_snprintf(fgs, sizeof fgs, "#%02x%02x%02x", fg.red >> 8, fg.green >> 8, fg.blue >> 8);
    g_snprintf(bgs, sizeof bgs, "#%02x%02x%02x", bg.red >> 8, bg.green >> 8, bg.blue >> 8);
    argv[n++] = xterm;
    argv[n++] = "-into";      argv[n++] = xid;
    argv[n++] = "-fa";        argv[n++] = fa;
    argv[n++] = "-fs";        argv[n++] = fs;
    argv[n++] = "-bg";        argv[n++] = bgs;
    argv[n++] = "-fg";        argv[n++] = fgs;
    argv[n++] = "-cr";        argv[n++] = fgs;   /* el cursor, del color del texto */
    argv[n++] = "-sb";        argv[n++] = "-rightbar";
    argv[n++] = "-sl";        argv[n++] = "5000";
    /* lo seleccionado va a PRIMARY (el botón del medio lo pega, también en
     * otras aplicaciones); Ctrl+Mayús+C / Ctrl+Mayús+V con CLIPBOARD; y
     * acepta teclas de CrowFiler (para seguir a la carpeta de la pestaña) */
    argv[n++] = "-xrm";       argv[n++] = "XTerm*allowSendEvents: true";
    argv[n++] = "-xrm";       argv[n++] = "XTerm*VT100.translations: #override "
                                              "Ctrl Shift <Key>C: copy-selection(CLIPBOARD)\\n"
                                              "Ctrl Shift <Key>V: insert-selection(CLIPBOARD)";
    argv[n] = NULL;
    if (!g_spawn_async(dir, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &w->term_pid, &err)) {
        error_dialog(GTK_WINDOW(w->win), _("Could not start the terminal"), err->message);
        g_error_free(err);
        gtk_widget_destroy(gtk_widget_get_parent(sock));   /* con sus botones */
        w->term_pid = 0;
    } else {
        w->term_is_vte = FALSE;
        w->term_shell = 0;   /* se averigua después: el hijo del xterm */
        w->term = sock;
        g_signal_connect(sock, "plug-removed", G_CALLBACK(on_plug_removed), w);
        g_signal_connect(sock, "plug-added", G_CALLBACK(on_plug_added), w);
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
    } else {
        /* ya estaba: que vaya a la carpeta de la pestaña (si el shell está
         * libre; si corre algo, como un ssh, se lo deja tranquilo) */
        CrowTab *t = crow_window_current_tab(w);
        if (t)
            term_follow(w, t->dir);
    }
    gtk_widget_show(w->term_box);
    prefs.terminal = TRUE;
    crow_window_terminal_shown(w, TRUE);
    gtk_widget_grab_focus(w->term);
#ifndef HAVE_VTE
    xterm_focus(w, CurrentTime, FALSE);   /* si el xterm todavía no está, lo hace on_plug_added */
#endif
}

static void
term_hide(CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);
    if (gtk_widget_get_visible(w->term_box))
        prefs.terminal_height = MAX(60, w->term_box->allocation.height);
#ifndef HAVE_VTE
    xterm_unfocus(w);
#endif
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
#ifndef HAVE_VTE
    else if (!w->term_xfocus)
        xterm_focus(w, CurrentTime, FALSE);
    else
        term_hide(w);
#else
    else if (!term_has_focus(w))
        gtk_widget_grab_focus(w->term);
    else
        term_hide(w);
#endif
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

/* Shift+F4: la terminal, a la carpeta de la pestaña (mostrándola si
 * estaba escondida). Lo que hubiera a medio escribir se borra, pero es a
 * pedido. */
void
term_go_here(CrowWindow *w)
{
    CrowTab *t = crow_window_current_tab(w);

    if (!w->term || !gtk_widget_get_visible(w->term_box)) {
        term_show(w);   /* recién abierta o escondida: term_show ya la lleva */
        return;
    }
    if (t)
        term_follow(w, t->dir);
}

/* La pestaña cambió de carpeta: si el shell espera un comando, "cd". */
void
term_follow(CrowWindow *w, GFile *dir)
{
    char *path, *q, *cmd;
    GPid  sh;

    if (!w->term || !dir)
        return;
    sh = w->term_shell;
#ifndef HAVE_VTE
    if (!sh && w->term_pid)   /* xterm: el shell es su hijo */
        sh = w->term_shell = child_of(w->term_pid);
#endif
    path = g_file_get_path(dir);
    if (!path || !sh || (w->term_dir && !strcmp(path, w->term_dir)) || !shell_idle(sh)) {
        g_free(path);
        return;   /* ya está ahí, o hay un programa corriendo (ssh, un editor…) */
    }
    q = g_shell_quote(path);
    /* Ctrl+E Ctrl+U borran lo que hubiera a medio escribir (como Dolphin);
     * el espacio adelante lo deja fuera del historial en bash */
    cmd = g_strdup_printf("\005\025 cd -- %s\n", q);
#ifdef HAVE_VTE
    vte_terminal_feed_child(VTE_TERMINAL(w->term), cmd, strlen(cmd));
#else
    if (!xterm_type(w, cmd)) {
        /* un nombre con letras que no se pueden teclear (acentos, ñ…): el
         * shell lo lee de un archivo */
        char *file = cd_file();
        g_free(cmd);
        cmd = NULL;
        if (file && g_file_set_contents(file, path, -1, NULL)) {
            char *fq = g_shell_quote(file);
            cmd = g_strdup_printf("\005\025 cd -- \"$(cat %s)\"\n", fq);
            g_free(fq);
            if (!xterm_type(w, cmd)) {
                g_free(cmd);
                cmd = NULL;
            }
        }
        g_free(file);
        if (!cmd) {
            g_free(q);
            g_free(path);
            return;
        }
    }
#endif
    g_free(w->term_dir);
    w->term_dir = path;
    w->term_expect_until = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
    g_free(cmd);
    g_free(q);
}

/* Teclas con el foco en la terminal: todas son de la terminal (Ctrl+C
 * corta un programa, no copia archivos), menos F4 y copiar/pegar con
 * Ctrl+Mayús+C / Ctrl+Mayús+V y Ctrl+Mayús+F4 (la apariencia). */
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
    if (ev->keyval == GDK_F4 && mods == GDK_SHIFT_MASK) {
        term_go_here(w);   /* también desde adentro de la terminal */
        return TRUE;
    }
    if (ev->keyval == GDK_F4 && mods == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) {
        term_prefs_dialog(w);   /* Apariencia de la terminal, también desde adentro */
        return TRUE;
    }
#ifndef HAVE_VTE
    /* si la tecla llegó acá, el foco de X no lo tenía el xterm (otra
     * ventana se lo sacó): se lo devuelve, y las que siguen van a él */
    xterm_focus(w, ev->time, FALSE);
    return TRUE;
#endif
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

/* ---- el foco con xterm, desde la ventana ----------------------------- */

#ifndef HAVE_VTE
/* El foco de GTK fue a otro lado (un clic en los archivos, Tab, F6): el
 * teclado vuelve a la ventana. */
static void
on_set_focus(GtkWindow *win, GtkWidget *widget, CrowWindow *w)
{
    if (w->term_xfocus && widget != w->term)
        xterm_unfocus(w);
}

static gboolean
refocus_idle(gpointer data)
{
    CrowWindow *w = data;
    if (w->term && w->term_xfocus)
        xterm_focus(w, CurrentTime, FALSE);
    return FALSE;
}

/* La ventana volvió a ser la activa (Alt+Tab, un clic en el título): si
 * se estaba escribiendo en la terminal, el teclado vuelve a ella. */
static gboolean
on_win_focus_in(GtkWidget *win, GdkEventFocus *ev, CrowWindow *w)
{
    if (w->term && w->term_xfocus)
        g_idle_add(refocus_idle, w);
    return FALSE;
}
#endif

void
term_window_setup(CrowWindow *w)
{
#ifndef HAVE_VTE
    g_signal_connect(w->win, "set-focus", G_CALLBACK(on_set_focus), w);
    g_signal_connect(w->win, "focus-in-event", G_CALLBACK(on_win_focus_in), w);
#else
    (void)w;
#endif
}

/* ---- apariencia: colores y letra -------------------------------------- */

/* Aplicar los colores y la letra a la terminal abierta de esta ventana.
 * vte cambia al instante; xterm se vuelve a abrir (no se le pueden
 * cambiar desde afuera). */
void
term_apply(CrowWindow *w)
{
    if (!w->term)
        return;
#ifdef HAVE_VTE
    {
        GdkColor fg, bg, pal[16];
        int      i;
        term_colors(&fg, &bg);
        for (i = 0; i < 16; i++)
            gdk_color_parse(palette_hex[i], &pal[i]);
        vte_terminal_set_colors(VTE_TERMINAL(w->term), &fg, &bg, pal, 16);
        vte_terminal_set_font_from_string(VTE_TERMINAL(w->term), prefs.terminal_font);
    }
#else
    {
        gboolean shown = gtk_widget_get_visible(w->term_box);
        term_gone(w);
        if (shown)
            term_show(w);
    }
#endif
}

typedef struct {
    GtkWidget *font, *fg, *bg, *preset, *sample, *sample_box;
    gboolean   setting;
} AppDlg;

static const struct { const char *name, *fg, *bg; } presets[] = {
    { N_("Tango (dark)"),       "#d3d7cf", "#2e3436" },
    { N_("Light"),              "#2e3436", "#ffffff" },
    { N_("Green phosphor"),     "#33ff66", "#0a1a0a" },
    { N_("Amber"),              "#ffb000", "#1a1000" },
    { N_("Solarized dark"),     "#93a1a1", "#002b36" },
    { N_("White on black"),     "#ffffff", "#000000" },
};

static void
update_sample(AppDlg *a)
{
    GdkColor              fg, bg;
    PangoFontDescription *fd;

    gtk_color_button_get_color(GTK_COLOR_BUTTON(a->fg), &fg);
    gtk_color_button_get_color(GTK_COLOR_BUTTON(a->bg), &bg);
    fd = pango_font_description_from_string(gtk_font_button_get_font_name(GTK_FONT_BUTTON(a->font)));
    gtk_widget_modify_fg(a->sample, GTK_STATE_NORMAL, &fg);
    gtk_widget_modify_bg(a->sample_box, GTK_STATE_NORMAL, &bg);
    gtk_widget_modify_font(a->sample, fd);
    pango_font_description_free(fd);
}

static void
on_changed(GtkWidget *any, AppDlg *a)
{
    if (!a->setting)   /* tocar un color a mano: ya no es ningún esquema */
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->preset), -1);
    update_sample(a);
}

static void
on_preset(GtkComboBox *c, AppDlg *a)
{
    int      i = gtk_combo_box_get_active(c);
    GdkColor col;

    if (i < 0 || i >= (int)G_N_ELEMENTS(presets))
        return;
    a->setting = TRUE;
    gdk_color_parse(presets[i].fg, &col);
    gtk_color_button_set_color(GTK_COLOR_BUTTON(a->fg), &col);
    gdk_color_parse(presets[i].bg, &col);
    gtk_color_button_set_color(GTK_COLOR_BUTTON(a->bg), &col);
    a->setting = FALSE;
    update_sample(a);
}

static char *
color_hex(GtkWidget *b)
{
    GdkColor c;
    gtk_color_button_get_color(GTK_COLOR_BUTTON(b), &c);
    return g_strdup_printf("#%02x%02x%02x", c.red >> 8, c.green >> 8, c.blue >> 8);
}

static GtkWidget *
row(GtkWidget *table, int r, const char *label, GtkWidget *what)
{
    GtkWidget *l = gtk_label_new_with_mnemonic(label);
    gtk_misc_set_alignment(GTK_MISC(l), 0, .5);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), what);
    gtk_table_attach(GTK_TABLE(table), l, 0, 1, r, r + 1, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(table), what, 1, 2, r, r + 1, GTK_EXPAND | GTK_FILL, 0, 0, 0);
    return l;
}

/* Ver → Apariencia de la terminal (Ctrl+Mayús+F4): colores y letra. */
void
term_prefs_dialog(CrowWindow *w)
{
    AppDlg     a = { 0 };
    GtkWidget *d, *table, *frame, *note;
    GdkColor   fg, bg;
    guint      i;
    int        r;

    d = gtk_dialog_new_with_buttons(_("Terminal Appearance"), GTK_WINDOW(w->win),
                                    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT | GTK_DIALOG_NO_SEPARATOR,
                                    _("_Defaults"), 1,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_window_set_resizable(GTK_WINDOW(d), FALSE);
    table = gtk_table_new(5, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(table), 6);
    gtk_table_set_col_spacings(GTK_TABLE(table), 12);
    gtk_container_set_border_width(GTK_CONTAINER(table), 10);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), table, TRUE, TRUE, 0);

    a.preset = gtk_combo_box_new_text();
    for (i = 0; i < G_N_ELEMENTS(presets); i++)
        gtk_combo_box_append_text(GTK_COMBO_BOX(a.preset), _(presets[i].name));
    row(table, 0, _("_Scheme:"), a.preset);

    term_colors(&fg, &bg);
    a.fg = gtk_color_button_new_with_color(&fg);
    gtk_color_button_set_title(GTK_COLOR_BUTTON(a.fg), _("Text Color"));
    row(table, 1, _("_Text:"), a.fg);
    a.bg = gtk_color_button_new_with_color(&bg);
    gtk_color_button_set_title(GTK_COLOR_BUTTON(a.bg), _("Background Color"));
    row(table, 2, _("_Background:"), a.bg);

    /* familia, estilo (negrita, cursiva) y tamaño, todo en el mismo botón */
    a.font = gtk_font_button_new_with_font(prefs.terminal_font);
    gtk_font_button_set_title(GTK_FONT_BUTTON(a.font), _("Terminal Font"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(a.font), TRUE);
    row(table, 3, _("_Font:"), a.font);

    /* cómo queda */
    frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_IN);
    a.sample_box = gtk_event_box_new();
    a.sample = gtk_label_new("usuario@pc:~/descargas$ ls\nfotos  informe.pdf  notas.txt\nusuario@pc:~/descargas$ _");
    gtk_misc_set_alignment(GTK_MISC(a.sample), 0, 0);
    gtk_misc_set_padding(GTK_MISC(a.sample), 8, 6);
    gtk_container_add(GTK_CONTAINER(a.sample_box), a.sample);
    gtk_container_add(GTK_CONTAINER(frame), a.sample_box);
    gtk_table_attach(GTK_TABLE(table), frame, 0, 2, 4, 5, GTK_FILL, GTK_FILL, 0, 4);
#ifndef HAVE_VTE
    note = gtk_label_new(_("With xterm, the terminal reopens to show the changes."));
    gtk_misc_set_alignment(GTK_MISC(note), 0, .5);
    gtk_table_attach(GTK_TABLE(table), note, 0, 2, 5, 6, GTK_FILL, 0, 0, 0);
#else
    (void)note;
#endif

    for (i = 0; i < G_N_ELEMENTS(presets); i++)   /* ¿es uno de los esquemas? */
        if (!g_ascii_strcasecmp(presets[i].fg, prefs.terminal_fg ? prefs.terminal_fg : DEFAULT_FG) &&
            !g_ascii_strcasecmp(presets[i].bg, prefs.terminal_bg ? prefs.terminal_bg : DEFAULT_BG))
            gtk_combo_box_set_active(GTK_COMBO_BOX(a.preset), i);
    g_signal_connect(a.preset, "changed", G_CALLBACK(on_preset), &a);
    g_signal_connect(a.fg, "color-set", G_CALLBACK(on_changed), &a);
    g_signal_connect(a.bg, "color-set", G_CALLBACK(on_changed), &a);
    g_signal_connect(a.font, "font-set", G_CALLBACK(on_changed), &a);
    update_sample(&a);
    gtk_widget_show_all(table);

    while ((r = gtk_dialog_run(GTK_DIALOG(d))) == 1) {   /* Valores por defecto */
        GdkColor c;
        a.setting = TRUE;
        gtk_combo_box_set_active(GTK_COMBO_BOX(a.preset), 0);
        gdk_color_parse(DEFAULT_FG, &c);
        gtk_color_button_set_color(GTK_COLOR_BUTTON(a.fg), &c);
        gdk_color_parse(DEFAULT_BG, &c);
        gtk_color_button_set_color(GTK_COLOR_BUTTON(a.bg), &c);
        gtk_font_button_set_font_name(GTK_FONT_BUTTON(a.font), "Monospace 10");
        a.setting = FALSE;
        update_sample(&a);
    }
    if (r == GTK_RESPONSE_OK) {
        g_free(prefs.terminal_fg);
        prefs.terminal_fg = color_hex(a.fg);
        g_free(prefs.terminal_bg);
        prefs.terminal_bg = color_hex(a.bg);
        g_free(prefs.terminal_font);
        prefs.terminal_font = g_strdup(gtk_font_button_get_font_name(GTK_FONT_BUTTON(a.font)));
        prefs_save();
        crow_windows_terminal_changed();
    }
    gtk_widget_destroy(d);
}
