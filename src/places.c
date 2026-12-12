/* places.c - panel lateral: lugares, dispositivos y marcadores
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * - Lugares: carpeta personal, las carpetas de XDG (Escritorio,
 *   Documentos…) y, si falta ~/.config/user-dirs.dirs, las que existan con
 *   los nombres de siempre; el sistema de archivos y la papelera.
 * - Dispositivos: pendrives, discos y carpetas de red, con GVolumeMonitor
 *   de GIO (gvfs + udisks2 + polkit): montar, desmontar y expulsar sin ser
 *   root, como en Thunar o PCManFM.
 * - Marcadores: los de GTK (~/.config/gtk-3.0/bookmarks y
 *   ~/.gtk-bookmarks), compartidos con Thunar y los diálogos de abrir y
 *   guardar. Se escriben los dos archivos, así los ven los programas GTK2
 *   y los GTK3.
 */
#include <string.h>
#include "crowfiler.h"

enum { P_ICON, P_NAME, P_URI, P_KIND, P_OBJECT, P_EJECT, P_INDEX, P_N };
enum { K_HEADER, K_SEP, K_PLACE, K_BOOKMARK, K_VOLUME, K_MOUNT };

typedef struct {
    char *uri;
    char *label;   /* NULL: el nombre de la carpeta */
} Bookmark;

static GList          *bookmarks;      /* Bookmark* */
static GList          *sidebars;       /* CrowWindow* con panel */
static GVolumeMonitor *vmon;
static GFileMonitor   *bm_mon[2];

/* ---- marcadores: archivos -------------------------------------------- */

static char *
bm_file(int i)
{
    return i == 0 ? g_build_filename(g_get_user_config_dir(), "gtk-3.0", "bookmarks", NULL)
                  : g_build_filename(g_get_home_dir(), ".gtk-bookmarks", NULL);
}

static void
bm_free(Bookmark *b)
{
    g_free(b->uri);
    g_free(b->label);
    g_free(b);
}

static void
bm_load(void)
{
    GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);
    int         f;

    g_list_free_full(bookmarks, (GDestroyNotify)bm_free);
    bookmarks = NULL;
    for (f = 0; f < 2; f++) {
        char  *path = bm_file(f), *data = NULL, **lines;
        int    i;
        if (g_file_get_contents(path, &data, NULL, NULL)) {
            lines = g_strsplit(data, "\n", -1);
            for (i = 0; lines[i]; i++) {
                char     *line = g_strstrip(lines[i]), *sp;
                Bookmark *b;
                if (!*line)
                    continue;
                sp = strchr(line, ' ');
                if (sp)
                    *sp++ = '\0';
                if (g_hash_table_contains(seen, line))
                    continue;
                b = g_new0(Bookmark, 1);
                b->uri = g_strdup(line);
                b->label = sp && *sp ? g_strdup(sp) : NULL;
                bookmarks = g_list_append(bookmarks, b);
                g_hash_table_add(seen, b->uri);
            }
            g_strfreev(lines);
            g_free(data);
        }
        g_free(path);
    }
    g_hash_table_destroy(seen);
}

static void
bm_save(void)
{
    GString *s = g_string_new(NULL);
    GList   *l;
    int      f;

    for (l = bookmarks; l; l = l->next) {
        Bookmark *b = l->data;
        g_string_append(s, b->uri);
        if (b->label)
            g_string_append_printf(s, " %s", b->label);
        g_string_append_c(s, '\n');
    }
    for (f = 0; f < 2; f++) {
        char *path = bm_file(f), *dir = g_path_get_dirname(path);
        g_mkdir_with_parents(dir, 0700);
        g_file_set_contents(path, s->str, s->len, NULL);
        g_free(dir);
        g_free(path);
    }
    g_string_free(s, TRUE);
}

static void refresh_all(void);

static guint bm_reload_id;

static gboolean
bm_reload(gpointer data)
{
    bm_reload_id = 0;
    bm_load();
    refresh_all();
    return FALSE;
}

/* otro programa (o otra ventana) cambió los marcadores */
static void
on_bm_changed(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer d)
{
    if (!bm_reload_id)
        bm_reload_id = g_timeout_add(300, bm_reload, NULL);
}

gboolean
bookmarks_has(GFile *dir)
{
    char  *uri = g_file_get_uri(dir);
    GList *l;
    gboolean found = FALSE;

    for (l = bookmarks; l && !found; l = l->next)
        found = g_str_equal(((Bookmark *)l->data)->uri, uri);
    g_free(uri);
    return found;
}

void
bookmarks_add(GFile *dir)
{
    Bookmark *b;

    if (bookmarks_has(dir))
        return;
    b = g_new0(Bookmark, 1);
    b->uri = g_file_get_uri(dir);
    bookmarks = g_list_append(bookmarks, b);
    bm_save();
    refresh_all();
}

/* ---- armar la lista -------------------------------------------------- */

static GtkListStore *
store_of(CrowWindow *w)
{
    return g_object_get_data(G_OBJECT(w->sidebar), "places-store");
}

static GtkTreeView *
view_of(CrowWindow *w)
{
    return g_object_get_data(G_OBJECT(w->sidebar), "places-view");
}

static void
add_row(GtkListStore *s, int kind, GIcon *icon, const char *name, const char *uri,
        GObject *obj, gboolean eject, int index)
{
    GtkTreeIter it;
    char       *m = kind == K_HEADER ? g_markup_printf_escaped("<b>%s</b>", name)
                                     : g_markup_escape_text(name ? name : "", -1);
    gtk_list_store_insert_with_values(s, &it, -1, P_ICON, icon, P_NAME, m, P_URI, uri,
                                      P_KIND, kind, P_OBJECT, obj, P_EJECT, eject,
                                      P_INDEX, index, -1);
    g_free(m);
}

static void
add_named(GtkListStore *s, int kind, const char *icon_name, const char *name, const char *path,
          int index)
{
    GIcon *ic = g_themed_icon_new_with_default_fallbacks(icon_name);
    char  *uri = g_filename_to_uri(path, NULL, NULL);
    if (uri)
        add_row(s, kind, ic, name, uri, NULL, FALSE, index);
    g_free(uri);
    g_object_unref(ic);
}

/* Carpeta especial de XDG, o la que exista con los nombres de siempre. */
static void
add_special(GtkListStore *s, GUserDirectory d, const char *icon, const char *const *names,
            GHashTable *seen)
{
    const char *p = g_get_user_special_dir(d);
    char       *found = NULL, *base;
    int         i;

    if (p && !g_str_equal(p, g_get_home_dir()) && g_file_test(p, G_FILE_TEST_IS_DIR))
        found = g_strdup(p);
    for (i = 0; !found && names[i]; i++) {
        char *c = g_build_filename(g_get_home_dir(), names[i], NULL);
        if (g_file_test(c, G_FILE_TEST_IS_DIR))
            found = c;
        else
            g_free(c);
    }
    if (!found || g_hash_table_contains(seen, found)) {
        g_free(found);
        return;
    }
    g_hash_table_add(seen, found);
    base = g_filename_display_basename(found);
    add_named(s, K_PLACE, icon, base, found, -1);
    g_free(base);
}

static gboolean
trash_supported(void)
{
    const char *const *schemes = g_vfs_get_supported_uri_schemes(g_vfs_get_default());
    int i;
    for (i = 0; schemes && schemes[i]; i++)
        if (g_str_equal(schemes[i], "trash"))
            return TRUE;
    return FALSE;
}

static void
add_devices(GtkListStore *s)
{
    GList   *vols, *mounts, *l;
    gboolean header = FALSE;
#define HEADER() do { if (!header) { add_row(s, K_SEP, NULL, NULL, NULL, NULL, FALSE, -1); \
                                     add_row(s, K_HEADER, NULL, _("Devices"), NULL, NULL, FALSE, -1); \
                                     header = TRUE; } } while (0)

    if (!vmon)
        return;
    /* volúmenes (con o sin montar): pendrives, particiones, CD… */
    vols = g_volume_monitor_get_volumes(vmon);
    for (l = vols; l; l = l->next) {
        GVolume *v = l->data;
        GMount  *m = g_volume_get_mount(v);
        GIcon   *ic = g_volume_get_icon(v);
        char    *name = g_volume_get_name(v);
        char    *uri = NULL;
        gboolean eject = g_volume_can_eject(v) || (m && g_mount_can_unmount(m));
        if (m) {
            GFile *root = g_mount_get_root(m);
            uri = g_file_get_uri(root);
            g_object_unref(root);
        }
        /* las particiones del sistema ya montadas sin poder desmontarse
         * (la raíz, /home…) no se muestran: para eso está «Sistema de archivos» */
        if (!(m && !g_mount_can_unmount(m) && !g_volume_can_eject(v))) {
            HEADER();
            add_row(s, m ? K_MOUNT : K_VOLUME, ic, name, uri, G_OBJECT(m ? (GObject *)m : (GObject *)v),
                    eject, -1);
        }
        g_free(uri);
        g_free(name);
        if (ic)
            g_object_unref(ic);
        if (m)
            g_object_unref(m);
    }
    g_list_free_full(vols, g_object_unref);

    /* lo montado sin volumen: carpetas de red (sftp, smb), imágenes ISO… */
    mounts = g_volume_monitor_get_mounts(vmon);
    for (l = mounts; l; l = l->next) {
        GMount  *m = l->data;
        GVolume *v = g_mount_get_volume(m);
        if (!v && !g_mount_is_shadowed(m)) {
            GFile *root = g_mount_get_root(m);
            char  *uri = g_file_get_uri(root), *name = g_mount_get_name(m);
            GIcon *ic = g_mount_get_icon(m);
            HEADER();
            add_row(s, K_MOUNT, ic, name, uri, G_OBJECT(m), g_mount_can_unmount(m), -1);
            g_free(name);
            g_free(uri);
            if (ic)
                g_object_unref(ic);
            g_object_unref(root);
        }
        if (v)
            g_object_unref(v);
    }
    g_list_free_full(mounts, g_object_unref);
#undef HEADER
}

static void
refresh(CrowWindow *w)
{
    static const char *const desk[]  = { "Escritorio", "Desktop", NULL };
    static const char *const docs[]  = { "Documentos", "Documents", NULL };
    static const char *const down[]  = { "Descargas", "Downloads", NULL };
    static const char *const pics[]  = { "Imágenes", "Imagenes", "Pictures", NULL };
    static const char *const music[] = { "Música", "Musica", "Music", NULL };
    static const char *const vids[]  = { "Vídeos", "Videos", NULL };
    GtkListStore *s = store_of(w);
    GHashTable   *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GList        *l;
    int           i = 0;

    gtk_list_store_clear(s);
    add_row(s, K_HEADER, NULL, _("Places"), NULL, NULL, FALSE, -1);
    add_named(s, K_PLACE, "user-home", _("Home"), g_get_home_dir(), -1);
    g_hash_table_add(seen, g_strdup(g_get_home_dir()));
    add_special(s, G_USER_DIRECTORY_DESKTOP,   "user-desktop",     desk,  seen);
    add_special(s, G_USER_DIRECTORY_DOCUMENTS, "folder-documents", docs,  seen);
    add_special(s, G_USER_DIRECTORY_DOWNLOAD,  "folder-download",  down,  seen);
    add_special(s, G_USER_DIRECTORY_PICTURES,  "folder-pictures",  pics,  seen);
    add_special(s, G_USER_DIRECTORY_MUSIC,     "folder-music",     music, seen);
    add_special(s, G_USER_DIRECTORY_VIDEOS,    "folder-videos",    vids,  seen);
    add_named(s, K_PLACE, "drive-harddisk", _("File System"), "/", -1);
    if (trash_supported()) {
        GIcon *ic = g_themed_icon_new_with_default_fallbacks("user-trash");
        add_row(s, K_PLACE, ic, _("Trash"), "trash:///", NULL, FALSE, -1);
        g_object_unref(ic);
    }
    g_hash_table_destroy(seen);

    add_devices(s);

    add_row(s, K_SEP, NULL, NULL, NULL, NULL, FALSE, -1);
    add_row(s, K_HEADER, NULL, _("Bookmarks"), NULL, NULL, FALSE, -1);
    for (l = bookmarks; l; l = l->next, i++) {
        Bookmark *b = l->data;
        GFile    *f = g_file_new_for_uri(b->uri);
        GIcon    *ic = g_themed_icon_new_with_default_fallbacks(
                           g_file_is_native(f) ? "folder" : "folder-remote");
        char     *name;
        if (b->label)
            name = g_strdup(b->label);
        else {
            char *base = g_file_get_basename(f);
            name = base ? g_filename_display_name(base) : g_strdup(b->uri);
            g_free(base);
        }
        add_row(s, K_BOOKMARK, ic, name, b->uri, NULL, FALSE, i);
        g_free(name);
        g_object_unref(ic);
        g_object_unref(f);
    }
    places_select_current(w);
}

static void
refresh_all(void)
{
    GList *l;
    for (l = sidebars; l; l = l->next)
        refresh(l->data);
}

void
places_refresh(CrowWindow *w)
{
    refresh(w);
}

void
places_select_current(CrowWindow *w)
{
    CrowTab          *t = crow_window_current_tab(w);
    GtkTreeModel     *m;
    GtkTreeSelection *sel;
    GtkTreeIter       it;
    char             *cur;
    gboolean          found = FALSE;

    if (!t || !w->sidebar)
        return;
    m = GTK_TREE_MODEL(store_of(w));
    sel = gtk_tree_view_get_selection(view_of(w));
    cur = g_file_get_uri(t->dir);
    if (gtk_tree_model_get_iter_first(m, &it)) {
        do {
            char *uri;
            gtk_tree_model_get(m, &it, P_URI, &uri, -1);
            if (uri && g_str_equal(uri, cur)) {
                gtk_tree_selection_select_iter(sel, &it);
                found = TRUE;
            }
            g_free(uri);
        } while (!found && gtk_tree_model_iter_next(m, &it));
    }
    if (!found)
        gtk_tree_selection_unselect_all(sel);
    g_free(cur);
}

/* ---- montar, desmontar, expulsar ------------------------------------- */

typedef struct {
    CrowWindow *w;
    GtkWidget  *win;      /* ref: la ventana puede cerrarse antes */
    gboolean    new_tab;
} MountReq;

static void
req_free(MountReq *r)
{
    g_object_unref(r->win);
    g_free(r);
}

static void
mounted_cb(GObject *src, GAsyncResult *res, gpointer data)
{
    MountReq *r = data;
    GError   *err = NULL;
    GVolume  *v = G_VOLUME(src);

    if (!g_volume_mount_finish(v, res, &err)) {
        if (!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_FAILED_HANDLED)) {
            char *name = g_volume_get_name(v);
            char *msg = g_strdup_printf(_("Could not mount “%s”"), name);
            error_dialog(GTK_WINDOW(r->win), msg, err->message);
            g_free(msg);
            g_free(name);
        }
        g_error_free(err);
    } else if (gtk_widget_get_visible(r->win)) {
        GMount *m = g_volume_get_mount(v);
        if (m) {
            GFile *root = g_mount_get_root(m);
            crow_window_go(r->w, root, r->new_tab);
            g_object_unref(root);
            g_object_unref(m);
        }
    }
    req_free(r);
}

static void
mount_and_open(CrowWindow *w, GVolume *v, gboolean new_tab)
{
    MountReq        *r = g_new0(MountReq, 1);
    GMountOperation *op = gtk_mount_operation_new(GTK_WINDOW(w->win));   /* contraseñas (LUKS, red) */

    r->w = w;
    r->win = g_object_ref(w->win);
    r->new_tab = new_tab;
    g_volume_mount(v, G_MOUNT_MOUNT_NONE, op, NULL, mounted_cb, r);
    g_object_unref(op);
}

/* Las pestañas que están adentro del dispositivo se van a la carpeta
 * personal: si no, el sistema diría que está "ocupado". */
static void
leave_mount(GFile *root)
{
    crow_windows_leave(root);
}

static gboolean
check_busy(CrowWindow *w, GFile *root, const char *name)
{
    if (jobs_busy_on(root)) {
        char *msg = g_strdup_printf(_("“%s” is still being copied to or from"), name);
        error_dialog(GTK_WINDOW(w->win), msg,
                     _("Wait until the copy finishes (or cancel it) before removing the device. "
                       "Unplugging it now could leave files incomplete."));
        g_free(msg);
        return TRUE;
    }
    return FALSE;
}

typedef struct {
    GtkWidget *win;
    char      *name;
    gboolean   eject;
} EjectReq;

static void
ejected_cb(GObject *src, GAsyncResult *res, gpointer data)
{
    EjectReq *r = data;
    GError   *err = NULL;
    gboolean  ok;

    if (G_IS_VOLUME(src))
        ok = g_volume_eject_with_operation_finish(G_VOLUME(src), res, &err);
    else if (r->eject)
        ok = g_mount_eject_with_operation_finish(G_MOUNT(src), res, &err);
    else
        ok = g_mount_unmount_with_operation_finish(G_MOUNT(src), res, &err);

    if (!ok) {
        if (!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_FAILED_HANDLED)) {
            char *msg = g_strdup_printf(r->eject ? _("Could not eject “%s”")
                                                 : _("Could not unmount “%s”"), r->name);
            const char *why = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_BUSY)
                ? _("Some program is still using it (maybe a terminal or a file open in "
                    "another program). Close it and try again.")
                : err->message;
            error_dialog(gtk_widget_get_visible(r->win) ? GTK_WINDOW(r->win) : NULL, msg, why);
            g_free(msg);
        }
        g_error_free(err);
    } else if (gtk_widget_get_visible(r->win)) {
        /* aviso tranquilo en la barra de estado, sin ventana que cerrar */
        CrowWindow *w = g_object_get_data(G_OBJECT(r->win), "crow-window");
        if (w) {
            char *msg = g_strdup_printf(_("“%s” can be unplugged now"), r->name);
            crow_window_flash(w, msg);
            g_free(msg);
        }
    }
    g_object_unref(r->win);
    g_free(r->name);
    g_free(r);
}

/* Expulsar (o desmontar, si el dispositivo no se expulsa). Antes se
 * espera a las copias y se sacan las pestañas que estén adentro; la
 * expulsión vacía los búferes del sistema, así nada queda a medio escribir. */
static void
eject_row(CrowWindow *w, GObject *obj, gboolean only_unmount)
{
    GMount          *m = G_IS_MOUNT(obj) ? g_object_ref(G_MOUNT(obj)) : g_volume_get_mount(G_VOLUME(obj));
    GVolume         *v = G_IS_VOLUME(obj) ? g_object_ref(G_VOLUME(obj)) : g_mount_get_volume(G_MOUNT(obj));
    GMountOperation *op = gtk_mount_operation_new(GTK_WINDOW(w->win));
    EjectReq        *r = g_new0(EjectReq, 1);

    r->win = g_object_ref(w->win);
    r->name = m ? g_mount_get_name(m) : v ? g_volume_get_name(v) : g_strdup("?");
    if (m) {
        GFile *root = g_mount_get_root(m);
        if (check_busy(w, root, r->name)) {
            g_object_unref(root);
            g_object_unref(op);
            g_object_unref(r->win);
            g_free(r->name);
            g_free(r);
            g_object_unref(m);
            if (v)
                g_object_unref(v);
            return;
        }
        leave_mount(root);
        g_object_unref(root);
    }
    if (!only_unmount && v && g_volume_can_eject(v)) {
        r->eject = TRUE;
        g_volume_eject_with_operation(v, G_MOUNT_UNMOUNT_NONE, op, NULL, ejected_cb, r);
    } else if (!only_unmount && m && g_mount_can_eject(m)) {
        r->eject = TRUE;
        g_mount_eject_with_operation(m, G_MOUNT_UNMOUNT_NONE, op, NULL, ejected_cb, r);
    } else if (m) {
        g_mount_unmount_with_operation(m, G_MOUNT_UNMOUNT_NONE, op, NULL, ejected_cb, r);
    } else {
        g_object_unref(r->win);
        g_free(r->name);
        g_free(r);
    }
    g_object_unref(op);
    if (m)
        g_object_unref(m);
    if (v)
        g_object_unref(v);
}

/* ---- abrir una fila ---------------------------------------------------- */

static gboolean
row_at(CrowWindow *w, GtkTreePath *p, GtkTreeIter *it)
{
    return gtk_tree_model_get_iter(GTK_TREE_MODEL(store_of(w)), it, p);
}

static void
open_iter(CrowWindow *w, GtkTreeIter *it, gboolean new_tab)
{
    GtkTreeModel *m = GTK_TREE_MODEL(store_of(w));
    char         *uri;
    int           kind;
    GObject      *obj;

    gtk_tree_model_get(m, it, P_URI, &uri, P_KIND, &kind, P_OBJECT, &obj, -1);
    if (kind == K_VOLUME && obj) {
        mount_and_open(w, G_VOLUME(obj), new_tab);
    } else if (uri) {
        GFile *f = g_file_new_for_uri(uri);
        crow_window_go(w, f, new_tab);
        g_object_unref(f);
    }
    if (obj)
        g_object_unref(obj);
    g_free(uri);
}

/* ---- menú del clic derecho -------------------------------------------- */

typedef struct {
    CrowWindow  *w;
    GtkTreeRowReference *row;
} RowAct;

static void
rowact_free(gpointer p)
{
    RowAct *a = p;
    gtk_tree_row_reference_free(a->row);
    g_free(a);
}

static gboolean
rowact_iter(RowAct *a, GtkTreeIter *it)
{
    GtkTreePath *p = gtk_tree_row_reference_get_path(a->row);
    gboolean     ok = p && row_at(a->w, p, it);
    if (p)
        gtk_tree_path_free(p);
    return ok;
}

static int
rowact_index(RowAct *a)
{
    GtkTreeIter it;
    int         idx = -1;
    if (rowact_iter(a, &it))
        gtk_tree_model_get(GTK_TREE_MODEL(store_of(a->w)), &it, P_INDEX, &idx, -1);
    return idx;
}

static void
m_open(GtkMenuItem *mi, RowAct *a)
{
    GtkTreeIter it;
    if (rowact_iter(a, &it))
        open_iter(a->w, &it, FALSE);
}

static void
m_open_tab(GtkMenuItem *mi, RowAct *a)
{
    GtkTreeIter it;
    if (rowact_iter(a, &it))
        open_iter(a->w, &it, TRUE);
}

static void
m_rename(GtkMenuItem *mi, RowAct *a)
{
    int        idx = rowact_index(a);
    Bookmark  *b = idx >= 0 ? g_list_nth_data(bookmarks, idx) : NULL;
    GtkWidget *d, *e, *area;
    char      *cur;

    if (!b)
        return;
    if (b->label)
        cur = g_strdup(b->label);
    else {
        GFile *f = g_file_new_for_uri(b->uri);
        char  *base = g_file_get_basename(f);
        cur = base ? g_filename_display_name(base) : g_strdup(b->uri);
        g_free(base);
        g_object_unref(f);
    }
    d = gtk_dialog_new_with_buttons(_("Rename Bookmark"), GTK_WINDOW(a->w->win),
                                    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    _("_Rename"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    area = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(area), 8);
    gtk_box_set_spacing(GTK_BOX(area), 6);
    e = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e), cur);
    gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
    gtk_box_pack_start(GTK_BOX(area), gtk_label_new(_("Name shown in the side panel:")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area), e, FALSE, FALSE, 0);
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        const char *t = gtk_entry_get_text(GTK_ENTRY(e));
        g_free(b->label);
        /* vacío: vuelve a mostrar el nombre de la carpeta */
        b->label = *t ? g_strdup(t) : NULL;
        bm_save();
        refresh_all();
    }
    gtk_widget_destroy(d);
    g_free(cur);
}

static void
bm_remove_index(int idx)
{
    GList *l = g_list_nth(bookmarks, idx);
    if (!l)
        return;
    bm_free(l->data);
    bookmarks = g_list_delete_link(bookmarks, l);
    bm_save();
    refresh_all();
}

static void
bm_move(int idx, int delta)
{
    GList *l = g_list_nth(bookmarks, idx);
    int    to = idx + delta;
    gpointer b;

    if (!l || to < 0 || to >= (int)g_list_length(bookmarks))
        return;
    b = l->data;
    bookmarks = g_list_delete_link(bookmarks, l);
    bookmarks = g_list_insert(bookmarks, b, to);
    bm_save();
    refresh_all();
}

static void m_remove(GtkMenuItem *mi, RowAct *a) { bm_remove_index(rowact_index(a)); }
static void m_up(GtkMenuItem *mi, RowAct *a)     { bm_move(rowact_index(a), -1); }
static void m_down(GtkMenuItem *mi, RowAct *a)   { bm_move(rowact_index(a), +1); }

static void
m_eject(GtkMenuItem *mi, RowAct *a)
{
    GtkTreeIter it;
    GObject    *obj;
    if (!rowact_iter(a, &it))
        return;
    gtk_tree_model_get(GTK_TREE_MODEL(store_of(a->w)), &it, P_OBJECT, &obj, -1);
    if (obj) {
        eject_row(a->w, obj, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(mi), "unmount")));
        g_object_unref(obj);
    }
}

static void
m_mount(GtkMenuItem *mi, RowAct *a)
{
    GtkTreeIter it;
    GObject    *obj;
    if (!rowact_iter(a, &it))
        return;
    gtk_tree_model_get(GTK_TREE_MODEL(store_of(a->w)), &it, P_OBJECT, &obj, -1);
    if (obj && G_IS_VOLUME(obj))
        mount_and_open(a->w, G_VOLUME(obj), FALSE);
    if (obj)
        g_object_unref(obj);
}

static void
m_props(GtkMenuItem *mi, RowAct *a)
{
    GtkTreeIter it;
    char       *uri;
    if (!rowact_iter(a, &it))
        return;
    gtk_tree_model_get(GTK_TREE_MODEL(store_of(a->w)), &it, P_URI, &uri, -1);
    if (uri) {
        GList *one = g_list_prepend(NULL, g_file_new_for_uri(uri));
        props_show(GTK_WINDOW(a->w->win), one);
        g_list_free_full(one, g_object_unref);
        g_free(uri);
    }
}

static GtkWidget *
item(GtkWidget *menu, const char *stock, const char *label, const char *accel,
     GCallback cb, RowAct *a, gboolean sensitive)
{
    GtkWidget *mi = gtk_image_menu_item_new_with_mnemonic(label);
    if (stock)
        gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(mi),
                                      gtk_image_new_from_icon_name(stock, GTK_ICON_SIZE_MENU));
    if (accel) {
        /* solo para mostrar el atajo: el grupo no está en ninguna ventana,
         * las teclas las atiende on_key */
        static GtkAccelGroup *shown;
        guint           key;
        GdkModifierType mods;
        if (!shown)
            shown = gtk_accel_group_new();
        gtk_accelerator_parse(accel, &key, &mods);
        gtk_widget_add_accelerator(mi, "activate", shown, key, mods, GTK_ACCEL_VISIBLE);
    }
    gtk_widget_set_sensitive(mi, sensitive);
    g_signal_connect(mi, "activate", cb, a);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    return mi;
}

static void
popup_row(CrowWindow *w, GtkTreePath *p, GdkEventButton *ev)
{
    GtkTreeModel *m = GTK_TREE_MODEL(store_of(w));
    GtkTreeIter   it;
    GtkWidget    *menu;
    RowAct       *a;
    int           kind, idx;
    GObject      *obj;

    if (!row_at(w, p, &it))
        return;
    gtk_tree_model_get(m, &it, P_KIND, &kind, P_INDEX, &idx, P_OBJECT, &obj, -1);
    if (kind == K_HEADER || kind == K_SEP) {
        if (obj)
            g_object_unref(obj);
        return;
    }
    a = g_new0(RowAct, 1);
    a->w = w;
    a->row = gtk_tree_row_reference_new(m, p);
    menu = gtk_menu_new();
    g_object_set_data_full(G_OBJECT(menu), "rowact", a, rowact_free);

    item(menu, "document-open", _("_Open"), "Return", G_CALLBACK(m_open), a, TRUE);
    item(menu, "tab-new", _("Open in New _Tab"), "<control>Return", G_CALLBACK(m_open_tab), a, TRUE);
    if (kind == K_BOOKMARK) {
        int n = g_list_length(bookmarks);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
        item(menu, NULL, _("_Rename…"), "F2", G_CALLBACK(m_rename), a, TRUE);
        item(menu, "go-up", _("Move _Up"), "<alt>Up", G_CALLBACK(m_up), a, idx > 0);
        item(menu, "go-down", _("Move _Down"), "<alt>Down", G_CALLBACK(m_down), a, idx < n - 1);
        item(menu, "list-remove", _("Re_move Bookmark"), "Delete", G_CALLBACK(m_remove), a, TRUE);
    } else if (kind == K_VOLUME) {
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
        item(menu, "drive-removable-media", _("_Mount"), NULL, G_CALLBACK(m_mount), a, TRUE);
        if (obj && g_volume_can_eject(G_VOLUME(obj)))
            item(menu, "media-eject", _("_Eject"), "<control>E", G_CALLBACK(m_eject), a, TRUE);
    } else if (kind == K_MOUNT) {
        GtkWidget *um;
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
        um = item(menu, NULL, _("_Unmount"), NULL, G_CALLBACK(m_eject), a,
                  obj && g_mount_can_unmount(G_MOUNT(obj)));
        g_object_set_data(G_OBJECT(um), "unmount", GINT_TO_POINTER(1));
        item(menu, "media-eject", _("_Eject (Safely Remove)"), "<control>E", G_CALLBACK(m_eject), a,
             obj && (g_mount_can_eject(G_MOUNT(obj)) || g_mount_can_unmount(G_MOUNT(obj))));
    }
    if (kind != K_VOLUME) {
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
        item(menu, "document-properties", _("P_roperties"), NULL, G_CALLBACK(m_props), a, TRUE);
    }
    if (obj)
        g_object_unref(obj);
    gtk_widget_show_all(menu);
    g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev ? ev->button : 0,
                   ev ? ev->time : gtk_get_current_event_time());
}

/* ---- mouse y teclado -------------------------------------------------- */

static GtkTreeViewColumn *eject_col_of(GtkTreeView *tv)
{
    return g_object_get_data(G_OBJECT(tv), "eject-col");
}

static gboolean
focus_files_idle(gpointer data)
{
    CrowWindow *w = data;
    CrowTab    *t = crow_window_current_tab(w);
    if (t)
        tab_focus(t);
    return FALSE;
}

/* un clic alcanza (como en GNOME 2); el del medio abre otra pestaña;
 * el botón ⏏ de la derecha expulsa */
static gboolean
on_press(GtkWidget *tv, GdkEventButton *ev, CrowWindow *w)
{
    GtkTreePath       *p;
    GtkTreeViewColumn *col;
    GtkTreeIter        it;
    int                kind;
    gboolean           eject;
    GObject           *obj;

    if (ev->type != GDK_BUTTON_PRESS)
        return FALSE;
    if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(tv), (int)ev->x, (int)ev->y,
                                       &p, &col, NULL, NULL))
        return FALSE;
    if (!row_at(w, p, &it)) {
        gtk_tree_path_free(p);
        return FALSE;
    }
    gtk_tree_model_get(GTK_TREE_MODEL(store_of(w)), &it, P_KIND, &kind, P_EJECT, &eject,
                       P_OBJECT, &obj, -1);
    if (ev->button == 3) {
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), p);
        popup_row(w, p, ev);
    } else if (ev->button == 1 && eject && col == eject_col_of(GTK_TREE_VIEW(tv)) && obj) {
        eject_row(w, obj, FALSE);
    } else if ((ev->button == 1 || ev->button == 2) && kind != K_HEADER && kind != K_SEP) {
        open_iter(w, &it, ev->button == 2);
        /* con el mouse, el foco pasa a los archivos de la carpeta que se abrió */
        if (ev->button == 1 && crow_window_current_tab(w))
            g_idle_add(focus_files_idle, w);
    }
    if (obj)
        g_object_unref(obj);
    gtk_tree_path_free(p);
    return ev->button != 1 || kind == K_HEADER || kind == K_SEP;
}

static gboolean
selected_row(CrowWindow *w, GtkTreeIter *it, GtkTreePath **path)
{
    GtkTreeModel *m;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(view_of(w)), &m, it))
        return FALSE;
    if (path)
        *path = gtk_tree_model_get_path(m, it);
    return TRUE;
}

/* Teclas del panel: no deben llegar a los archivos (Supr no borra
 * archivos acá: quita el marcador). */
static gboolean
on_key(GtkWidget *tv, GdkEventKey *ev, CrowWindow *w)
{
    guint        mods = ev->state & gtk_accelerator_get_default_mod_mask();
    GtkTreeIter  it;
    GtkTreePath *p = NULL;
    int          kind, idx;
    GObject     *obj;
    gboolean     handled = TRUE;

    if (!selected_row(w, &it, &p))
        return FALSE;
    gtk_tree_model_get(GTK_TREE_MODEL(store_of(w)), &it, P_KIND, &kind, P_INDEX, &idx,
                       P_OBJECT, &obj, -1);
    if (ev->keyval == GDK_Return || ev->keyval == GDK_KP_Enter) {
        open_iter(w, &it, mods == GDK_CONTROL_MASK);
    } else if (ev->keyval == GDK_Menu || (ev->keyval == GDK_F10 && mods == GDK_SHIFT_MASK)) {
        popup_row(w, p, NULL);
    } else if (kind == K_BOOKMARK && ev->keyval == GDK_Delete && !mods) {
        bm_remove_index(idx);
    } else if (kind == K_BOOKMARK && mods == GDK_MOD1_MASK && ev->keyval == GDK_Up) {
        bm_move(idx, -1);
    } else if (kind == K_BOOKMARK && mods == GDK_MOD1_MASK && ev->keyval == GDK_Down) {
        bm_move(idx, +1);
    } else if (kind == K_BOOKMARK && ev->keyval == GDK_F2 && !mods) {
        RowAct a = { w, gtk_tree_row_reference_new(GTK_TREE_MODEL(store_of(w)), p) };
        m_rename(NULL, &a);
        gtk_tree_row_reference_free(a.row);
    } else if ((kind == K_MOUNT || kind == K_VOLUME) && obj && mods == GDK_CONTROL_MASK &&
               (ev->keyval == GDK_e || ev->keyval == GDK_E)) {
        eject_row(w, obj, FALSE);
    } else {
        handled = FALSE;
    }
    if (obj)
        g_object_unref(obj);
    gtk_tree_path_free(p);
    return handled;
}

/* ---- arrastrar y soltar sobre el panel -------------------------------- */

static const GtkTargetEntry targets[] = { { "text/uri-list", 0, 0 } };

/* Sobre un lugar, dispositivo montado o marcador: copiar/mover ahí.
 * Sobre la zona de marcadores (encabezado o abajo de todo): agregar las
 * carpetas como marcadores. */
static gboolean
drop_target(CrowWindow *w, GtkTreeView *tv, int x, int y, GtkTreePath **path, gboolean *as_bookmark)
{
    GtkTreeViewDropPosition pos;
    GtkTreeIter it;
    int         kind;
    char       *uri;

    *path = NULL;
    *as_bookmark = FALSE;
    if (!gtk_tree_view_get_dest_row_at_pos(tv, x, y, path, &pos)) {
        *as_bookmark = TRUE;   /* abajo de todo */
        return TRUE;
    }
    row_at(w, *path, &it);
    gtk_tree_model_get(GTK_TREE_MODEL(store_of(w)), &it, P_KIND, &kind, P_URI, &uri, -1);
    g_free(uri);
    if (kind == K_HEADER) {
        GtkTreePath *last = gtk_tree_path_copy(*path);
        char        *name;
        gtk_tree_model_get(GTK_TREE_MODEL(store_of(w)), &it, P_NAME, &name, -1);
        *as_bookmark = name && strstr(name, _("Bookmarks")) != NULL;
        g_free(name);
        gtk_tree_path_free(last);
        return *as_bookmark;
    }
    if (kind == K_SEP || kind == K_VOLUME)
        return FALSE;
    return TRUE;
}

static gboolean
on_drag_motion(GtkWidget *tv, GdkDragContext *ctx, int x, int y, guint time, CrowWindow *w)
{
    GtkTreePath    *p;
    gboolean        bm;
    GdkModifierType mods;

    if (!drop_target(w, GTK_TREE_VIEW(tv), x, y, &p, &bm)) {
        gtk_tree_view_set_drag_dest_row(GTK_TREE_VIEW(tv), NULL, 0);
        gdk_drag_status(ctx, 0, time);
        if (p)
            gtk_tree_path_free(p);
        return TRUE;
    }
    gdk_window_get_pointer(gtk_widget_get_window(tv), NULL, NULL, &mods);
    gtk_tree_view_set_drag_dest_row(GTK_TREE_VIEW(tv), p,
                                    bm ? GTK_TREE_VIEW_DROP_AFTER : GTK_TREE_VIEW_DROP_INTO_OR_AFTER);
    gdk_drag_status(ctx, bm ? GDK_ACTION_LINK & gdk_drag_context_get_actions(ctx) ? GDK_ACTION_LINK
                                                                                   : GDK_ACTION_COPY
                            : (mods & GDK_SHIFT_MASK) ? GDK_ACTION_MOVE : GDK_ACTION_COPY, time);
    if (p)
        gtk_tree_path_free(p);
    return TRUE;
}

static void
on_drag_leave(GtkWidget *tv, GdkDragContext *ctx, guint time, CrowWindow *w)
{
    gtk_tree_view_set_drag_dest_row(GTK_TREE_VIEW(tv), NULL, 0);
}

static gboolean
on_drag_drop(GtkWidget *tv, GdkDragContext *ctx, int x, int y, guint time, CrowWindow *w)
{
    gtk_drag_get_data(tv, ctx, gdk_atom_intern_static_string("text/uri-list"), time);
    return TRUE;
}

static void
on_drag_received(GtkWidget *tv, GdkDragContext *ctx, int x, int y, GtkSelectionData *sd,
                 guint info, guint time, CrowWindow *w)
{
    char       **uris = gtk_selection_data_get_uris(sd);
    GList       *files = uris_to_files((const char *const *)uris), *l;
    GtkTreePath *p;
    gboolean     bm, ok = FALSE;
    GdkModifierType mods;
    GFile       *move_dest = NULL;

    g_signal_stop_emission_by_name(tv, "drag-data-received");
    gtk_tree_view_set_drag_dest_row(GTK_TREE_VIEW(tv), NULL, 0);
    gdk_window_get_pointer(gtk_widget_get_window(tv), NULL, NULL, &mods);
    if (files && drop_target(w, GTK_TREE_VIEW(tv), x, y, &p, &bm)) {
        if (bm) {
            for (l = files; l; l = l->next)
                if (g_file_query_file_type(l->data, 0, NULL) == G_FILE_TYPE_DIRECTORY)
                    bookmarks_add(l->data);
            ok = TRUE;
        } else if (p) {
            GtkTreeIter it;
            char       *uri;
            row_at(w, p, &it);
            gtk_tree_model_get(GTK_TREE_MODEL(store_of(w)), &it, P_URI, &uri, -1);
            if (uri) {
                GFile *dest = g_file_new_for_uri(uri);
                /* a la papelera: siempre mover a la papelera */
                if (g_file_has_uri_scheme(dest, "trash"))
                    trash_files(GTK_WINDOW(w->win), files);
                else if (!(mods & GDK_SHIFT_MASK))
                    job_start(GTK_WINDOW(w->win), JOB_COPY, files, dest);
                else {
                    /* mover: se pregunta, después de terminar el arrastre */
                    move_dest = g_object_ref(dest);
                }
                g_object_unref(dest);
                g_free(uri);
                ok = TRUE;
            }
        }
        if (p)
            gtk_tree_path_free(p);
    }
    gtk_drag_finish(ctx, ok, FALSE, time);
    if (move_dest) {
        GdkDragAction act = confirm_move(GTK_WINDOW(w->win), files, move_dest);
        if (act)
            job_start(GTK_WINDOW(w->win), act == GDK_ACTION_MOVE ? JOB_MOVE : JOB_COPY,
                      files, move_dest);
        g_object_unref(move_dest);
    }
    g_list_free_full(files, g_object_unref);
    g_strfreev(uris);
}

/* ---- dibujo ----------------------------------------------------------- */

static gboolean
is_separator(GtkTreeModel *m, GtkTreeIter *it, gpointer data)
{
    int kind;
    gtk_tree_model_get(m, it, P_KIND, &kind, -1);
    return kind == K_SEP;
}

static gboolean
can_select(GtkTreeSelection *s, GtkTreeModel *m, GtkTreePath *p, gboolean cur, gpointer d)
{
    GtkTreeIter it;
    int         kind;
    gtk_tree_model_get_iter(m, &it, p);
    gtk_tree_model_get(m, &it, P_KIND, &kind, -1);
    return kind != K_HEADER && kind != K_SEP;
}

static void
icon_visible(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer d)
{
    int kind;
    gtk_tree_model_get(m, it, P_KIND, &kind, -1);
    g_object_set(r, "visible", kind != K_HEADER, NULL);
}

/* los volúmenes sin montar, en gris */
static void
name_style(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer d)
{
    int kind;
    gtk_tree_model_get(m, it, P_KIND, &kind, -1);
    g_object_set(r, "foreground", kind == K_VOLUME ? "#7a7a7a" : NULL,
                 "foreground-set", kind == K_VOLUME, NULL);
}

static void
on_volumes_changed(GVolumeMonitor *m, gpointer obj, gpointer data)
{
    refresh_all();
}

static void
on_mount_removed(GVolumeMonitor *m, GMount *mount, gpointer data)
{
    /* sacaron el pendrive sin expulsar: las pestañas que estaban adentro
     * vuelven a la carpeta personal, en vez de quedar en una carpeta que
     * ya no existe */
    GFile *root = g_mount_get_root(mount);
    crow_windows_leave(root);
    g_object_unref(root);
    refresh_all();
}

static void
on_sidebar_destroy(GtkWidget *sw, CrowWindow *w)
{
    sidebars = g_list_remove(sidebars, w);
}

static void
init_once(void)
{
    static gboolean done;
    int i;

    if (done)
        return;
    done = TRUE;
    bm_load();
    vmon = g_volume_monitor_get();
    g_signal_connect(vmon, "volume-added", G_CALLBACK(on_volumes_changed), NULL);
    g_signal_connect(vmon, "volume-removed", G_CALLBACK(on_volumes_changed), NULL);
    g_signal_connect(vmon, "volume-changed", G_CALLBACK(on_volumes_changed), NULL);
    g_signal_connect(vmon, "mount-added", G_CALLBACK(on_volumes_changed), NULL);
    g_signal_connect(vmon, "mount-changed", G_CALLBACK(on_volumes_changed), NULL);
    g_signal_connect(vmon, "mount-removed", G_CALLBACK(on_mount_removed), NULL);
    for (i = 0; i < 2; i++) {
        char  *path = bm_file(i);
        GFile *f = g_file_new_for_path(path);
        bm_mon[i] = g_file_monitor_file(f, G_FILE_MONITOR_NONE, NULL, NULL);
        if (bm_mon[i])
            g_signal_connect(bm_mon[i], "changed", G_CALLBACK(on_bm_changed), NULL);
        g_object_unref(f);
        g_free(path);
    }
}

GtkWidget *
places_new(CrowWindow *w)
{
    GtkListStore      *s;
    GtkWidget         *tv, *sw;
    GtkTreeViewColumn *c, *ec;
    GtkCellRenderer   *r;

    init_once();
    s = gtk_list_store_new(P_N, G_TYPE_ICON, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT,
                           G_TYPE_OBJECT, G_TYPE_BOOLEAN, G_TYPE_INT);
    tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(s));
    sw = gtk_scrolled_window_new(NULL, NULL);

    c = gtk_tree_view_column_new();
    r = gtk_cell_renderer_pixbuf_new();
    /* íconos de 20 px: entre los 16 de antes (chicos) y los 24 de la barra */
    g_object_set(r, "stock-size", gtk_icon_size_register("crowfiler-panel", 20, 20),
                 "xpad", 4, "ypad", 2, NULL);
    gtk_tree_view_column_pack_start(c, r, FALSE);
    gtk_tree_view_column_add_attribute(c, r, "gicon", P_ICON);
    gtk_tree_view_column_set_cell_data_func(c, r, icon_visible, NULL, NULL);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, "ypad", 1, NULL);
    gtk_tree_view_column_pack_start(c, r, TRUE);
    gtk_tree_view_column_add_attribute(c, r, "markup", P_NAME);
    gtk_tree_view_column_set_cell_data_func(c, r, name_style, NULL, NULL);
    gtk_tree_view_column_set_expand(c, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);

    /* botón ⏏ a la derecha de los dispositivos que se pueden sacar */
    ec = gtk_tree_view_column_new();
    r = gtk_cell_renderer_pixbuf_new();
    g_object_set(r, "icon-name", "media-eject", "stock-size", GTK_ICON_SIZE_MENU, "xpad", 4, NULL);
    gtk_tree_view_column_pack_start(ec, r, FALSE);
    gtk_tree_view_column_add_attribute(ec, r, "visible", P_EJECT);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), ec);
    g_object_set_data(G_OBJECT(tv), "eject-col", ec);

    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tv), FALSE);
    /* sin búsqueda al escribir: Ctrl+V tiene que pegar en la carpeta */
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(tv), FALSE);
    gtk_tree_view_set_row_separator_func(GTK_TREE_VIEW(tv), is_separator, NULL, NULL);
    gtk_tree_selection_set_select_function(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)),
                                           can_select, NULL, NULL);
    gtk_widget_set_has_tooltip(tv, FALSE);
    g_signal_connect(tv, "button-press-event", G_CALLBACK(on_press), w);
    g_signal_connect(tv, "key-press-event", G_CALLBACK(on_key), w);

    gtk_drag_dest_set(tv, 0, targets, G_N_ELEMENTS(targets),
                      GDK_ACTION_COPY | GDK_ACTION_MOVE | GDK_ACTION_LINK);
    g_signal_connect(tv, "drag-motion", G_CALLBACK(on_drag_motion), w);
    g_signal_connect(tv, "drag-leave", G_CALLBACK(on_drag_leave), w);
    g_signal_connect(tv, "drag-drop", G_CALLBACK(on_drag_drop), w);
    g_signal_connect(tv, "drag-data-received", G_CALLBACK(on_drag_received), w);

    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), tv);

    g_object_set_data_full(G_OBJECT(sw), "places-store", s, g_object_unref);
    g_object_set_data(G_OBJECT(sw), "places-view", tv);
    g_signal_connect(sw, "destroy", G_CALLBACK(on_sidebar_destroy), w);
    w->sidebar = sw;
    sidebars = g_list_append(sidebars, w);
    refresh(w);
    return sw;
}

GtkWidget *
places_view(CrowWindow *w)
{
    return GTK_WIDGET(view_of(w));
}
