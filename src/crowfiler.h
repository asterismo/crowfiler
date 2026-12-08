/* crowfiler.h - CrowFiler: administrador de archivos liviano en GTK2
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Este programa es software libre: podés redistribuirlo y/o modificarlo
 * bajo los términos de la Licencia Pública General GNU publicada por la
 * Free Software Foundation, versión 3 o (a tu elección) cualquier
 * versión posterior. Se distribuye SIN NINGUNA GARANTÍA. Ver COPYING.
 */
#ifndef CROWFILER_H
#define CROWFILER_H

#include <gtk/gtk.h>
#include <gio/gio.h>
#include <gdk/gdkkeysyms.h>
#include <libintl.h>

/* Traducciones (gettext). Los textos del código están en inglés; el
 * español y los demás idiomas están en po/. */
#define GETTEXT_PACKAGE "crowfiler"
#define _(s)  gettext(s)
#define N_(s) (s)

#define CROW_NAME    "CrowFiler"
#define CROW_VERSION "0.5.0"
#define CROW_URL     "https://github.com/asterismo/crowfiler"

/* Colores de la familia (PelicanMail, RhinoChat, LynxView) */
#define CROW_DARK   0x2B2D42
#define CROW_ORANGE 0xFF9F1C
#define CROW_YELLOW 0xFFC93C
#define CROW_BLUE   0x457B9D

/* ---- vistas -------------------------------------------------------- */
typedef enum { VIEW_ICONS, VIEW_DETAILS, VIEW_COMPACT, N_VIEWS } ViewMode;

/* columnas de orden (también son columnas del modelo, ver abajo) */
typedef enum { SORT_NAME, SORT_SIZE, SORT_TYPE, SORT_MTIME, N_SORTS } SortKey;

/* tamaños de ícono de la vista de íconos (después también de miniaturas) */
#define ICON_SIZE_MIN     24
#define ICON_SIZE_MAX     256
#define ICON_SIZE_DEFAULT 48
#define LIST_ICON_SIZE    16   /* vista detallada */
#define COMPACT_ICON_SIZE 24   /* vista compacta */

/* columnas del modelo de cada pestaña */
enum {
    COL_ICON,        /* GdkPixbuf al tamaño de la vista actual */
    COL_NAME,        /* nombre para mostrar (UTF-8) */
    COL_FILENAME,    /* nombre en disco (bytes, puede no ser UTF-8) */
    COL_COLLATE,     /* clave de orden natural ("archivo2" < "archivo10") */
    COL_IS_DIR,
    COL_HIDDEN,
    COL_SIZE,        /* gint64 (goffset): archivos de más de 2 GB en 32 bits */
    COL_SIZE_STR,
    COL_TYPE,        /* tipo MIME */
    COL_TYPE_STR,    /* descripción del tipo ("Imagen PNG") */
    COL_MTIME,       /* gint64, segundos */
    COL_MTIME_STR,
    COL_GICON,       /* GIcon, para volver a dibujar al cambiar el tamaño */
    COL_THUMB,       /* THUMB_NONE, _PENDING, _OK o _FAILED */
    N_COLS
};

enum { THUMB_NONE, THUMB_PENDING, THUMB_OK, THUMB_FAILED };

/* miniatura en camino (thumbs.c) */
typedef struct _ThumbJob ThumbJob;
struct _ThumbJob {
    GCancellable *cancel;     /* el del listado de la pestaña */
    char         *name;       /* nombre en disco, para encontrar la fila */
    char         *path, *uri, *mime;
    gint64        mtime;
    goffset       size;
    gboolean      large;      /* 256 px en vez de 128 */
    GdkPixbuf    *result;     /* NULL si no se pudo */
    gboolean      failed;
    void        (*done)(ThumbJob *);
};

typedef struct _CrowWindow CrowWindow;
typedef struct _CrowTab    CrowTab;

struct _CrowTab {
    CrowWindow   *win;
    GFile        *dir;
    GList        *back, *forward;   /* historial: GFile* */

    GtkListStore *store;
    GtkTreeModel *filter;           /* oculta los archivos ocultos */
    GHashTable   *rows;             /* nombre en disco -> GtkTreeIter* */
    int           n_items, n_hidden;
    goffset       total_size;

    GCancellable *cancel;           /* listado en curso */
    GFileMonitor *monitor;
    gboolean      loading;
    char         *select_after;     /* seleccionar al terminar de listar */
    char         *pending_select;   /* seleccionar cuando aparezca (carpeta nueva, renombrado) */
    char         *error;            /* error del último listado, o NULL */

    /* widgets */
    GtkWidget *page;                /* GtkVBox con la barra de error y el scroll */
    GtkWidget *errbar, *errlabel;
    GtkWidget *scroll;
    GtkAdjustment *vadj;            /* del scroll, para pedir miniaturas al bajar */
    GtkWidget *iconview;            /* vista de íconos y compacta */
    GtkWidget *treeview;            /* vista detallada */
    GtkTreeViewColumn *cols[N_SORTS];
    GtkWidget *label, *label_box, *spinner;
    guint      thumb_idle;          /* pedir las miniaturas de lo visible */
    ViewMode   mode;                /* vista armada en este momento */
};

struct _CrowWindow {
    GtkWidget      *win, *menubar, *toolbar, *location, *notebook;
    GtkWidget      *paned, *sidebar;
    GtkWidget      *st_items, *st_sel, *st_free, *zoom;
    GtkUIManager   *ui;
    GtkActionGroup *actions;
    gboolean        syncing;          /* actualizando menús desde el código */
    guint           status_idle;
    GCancellable   *free_cancel;      /* consulta de espacio libre */
    char           *flash;            /* aviso momentáneo en la barra de estado */
    guint           flash_id;
};

/* ---- preferencias (prefs.c) ----------------------------------------- */
typedef struct {
    ViewMode view;
    int      icon_size;
    SortKey  sort;
    gboolean sort_desc;
    gboolean show_hidden;
    gboolean dirs_first;
    gboolean sidebar;
    int      sidebar_width;
    int      win_w, win_h;
    gboolean maximized;
    int      col_width[N_SORTS];    /* anchos de la vista detallada */
    gboolean thumbnails;            /* miniaturas en la vista de íconos */
    int      thumb_max_mb;          /* no hacer miniaturas de archivos más grandes */
} Prefs;

extern Prefs prefs;
void prefs_load(void);
void prefs_save(void);

/* ---- ventana (window.c) --------------------------------------------- */
CrowWindow *crow_window_new(void);
CrowTab    *crow_window_add_tab(CrowWindow *w, GFile *dir, gboolean switch_to);
CrowTab    *crow_window_current_tab(CrowWindow *w);
void        crow_window_close_tab(CrowWindow *w, CrowTab *t);
void        crow_window_tab_changed(CrowWindow *w, CrowTab *t);  /* ubicación o contenido */
void        crow_window_update_status(CrowWindow *w);
void        crow_window_for_each_tab(CrowWindow *w, void (*fn)(CrowTab *));
void        crow_window_set_sort(CrowWindow *w, SortKey key, gboolean desc);
void        crow_window_go(CrowWindow *w, GFile *dir, gboolean new_tab);
void        crow_window_popup(CrowWindow *w, GdkEventButton *ev, gboolean on_item);
void        crow_window_update_actions(CrowWindow *w);

/* ---- pestañas (tab.c) ----------------------------------------------- */
CrowTab *tab_new(CrowWindow *w, GFile *dir);
void     tab_free(CrowTab *t);
void     tab_go(CrowTab *t, GFile *dir, gboolean add_history);
void     tab_reload(CrowTab *t);
void     tab_back(CrowTab *t);
void     tab_forward(CrowTab *t);
void     tab_up(CrowTab *t);
void     tab_set_view(CrowTab *t, ViewMode mode);
void     tab_apply_icon_size(CrowTab *t);
void     tab_apply_sort(CrowTab *t);
void     tab_apply_hidden(CrowTab *t);
GList   *tab_selected_files(CrowTab *t);     /* GFile*, liberar con g_list_free_full */
int      tab_selection_info(CrowTab *t, goffset *size);
void     tab_select_all(CrowTab *t);
void     tab_focus(CrowTab *t);
void     tab_activate_selection(CrowTab *t, gboolean new_tab);
char    *tab_title(CrowTab *t);
void     tab_select_when_ready(CrowTab *t, const char *name);
char    *tab_selection_type(CrowTab *t, gboolean *has_dir, gboolean *has_file);

/* ---- abrir con (openwith.c) ----------------------------------------- */
GList    *apps_for_type(const char *type);
gboolean  launch_with(GtkWindow *parent, GAppInfo *app, GList *files);
GAppInfo *choose_app(GtkWindow *parent, const char *what, const char *type, gboolean *remember);
void      open_with_dialog(GtkWindow *parent, GList *files, const char *type);

/* ---- tareas en segundo plano (jobs.c) -------------------------------- */
typedef enum { JOB_COPY, JOB_MOVE, JOB_DELETE } JobKind;
void     job_start(GtkWindow *parent, JobKind kind, GList *sources, GFile *dest);
void     delete_files(GtkWindow *parent, GList *files);
gboolean jobs_running(void);
void     crow_window_job_done(GtkWindow *win, GFile *dest, GList *names, gboolean long_job);
int      crow_window_count(void);

/* ---- portapapeles y arrastrar (clip.c) ------------------------------- */
void     clip_set(GList *files, gboolean cut);
void     clip_paste(CrowWindow *w, GFile *dest);
GList   *uris_to_files(const char *const *uris);
void     tab_setup_dnd(CrowTab *t, GtkWidget *view);

/* ---- operaciones (ops.c) y propiedades (props.c) --------------------- */
char *rename_file(GtkWindow *parent, GFile *file);
char *new_folder(GtkWindow *parent, GFile *dir);
int   trash_files(GtkWindow *parent, GList *files);
void  props_show(GtkWindow *parent, GList *files);

/* ---- miniaturas (thumbs.c) ------------------------------------------ */
void       thumbs_init(void);
gboolean   thumbs_can(const char *mime, goffset size);
void       thumbs_request(GCancellable *cancel, GFile *file, const char *name, const char *mime,
                          gint64 mtime, goffset size, gboolean large, void (*done)(ThumbJob *));
void       thumbs_forget(GCancellable *cancel);
GdkPixbuf *thumbs_lookup(const char *uri, gint64 mtime, gboolean large);
GdkPixbuf *thumbs_decorate(GdkPixbuf *src, int size);
void       tab_request_thumbs(CrowTab *t);
void       tab_apply_thumbnails(CrowTab *t);

/* ---- lugares (places.c) --------------------------------------------- */
GtkWidget *places_new(CrowWindow *w);
GtkWidget *places_view(CrowWindow *w);
gboolean   bookmarks_has(GFile *dir);
void       bookmarks_add(GFile *dir);
void       crow_windows_leave(GFile *root);
void       crow_window_flash(CrowWindow *w, const char *msg);
gboolean   jobs_busy_on(GFile *root);
void       places_refresh(CrowWindow *w);
void       places_select_current(CrowWindow *w);

/* ---- utilidades (util.c) -------------------------------------------- */
GdkPixbuf *icon_for_gicon(GIcon *gicon, int size, gboolean is_dir);
void       icon_cache_clear(void);
char      *format_size(goffset size);
char      *format_time(gint64 t);
char      *display_path(GFile *f);         /* ~/foo, /, trash:/// … */
GFile     *parse_location(const char *text, GFile *cwd);
void       open_file(GtkWindow *parent, GFile *file, GFileInfo *info);
void       error_dialog(GtkWindow *parent, const char *primary, const char *secondary);

#endif
