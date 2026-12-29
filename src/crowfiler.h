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
#include "exo/exo-icon-view.h"

/* Traducciones (gettext). Los textos del código están en inglés; el
 * español y los demás idiomas están en po/. */
#define GETTEXT_PACKAGE "crowfiler"
#define _(s)  gettext(s)
#define N_(s) (s)

#define CROW_NAME    "CrowFiler"
#define CROW_VERSION "0.6.0"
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
    COL_FOLDER,      /* en una búsqueda: la carpeta, relativa a donde se buscó */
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

/* lo que se pide de cada archivo para una fila */
#define CROW_LIST_ATTRS "standard::name,standard::display-name,standard::type," \
                        "standard::is-hidden,standard::is-backup,standard::size," \
                        "standard::fast-content-type,standard::is-symlink," \
                        "standard::target-uri,time::modified"

/* ---- buscar al estilo find (find.c) ----------------------------------- */
typedef struct {
    GFile   *root;        /* dónde se busca */
    char    *name;        /* patrón del nombre: "*.pdf", "*.jpg; *.png", o una regex */
    gboolean regex;       /* el patrón es una expresión regular */
    gboolean match_case;  /* distinguir mayúsculas (y tildes) */
    int      type;        /* 0 todo, 1 archivos, 2 carpetas */
    int      size_op;     /* 0 cualquiera, 1 al menos, 2 como mucho */
    double   size_val;
    int      size_unit;   /* 0 bytes, 1 KB, 2 MB, 3 GB */
    int      date_op;     /* 0 cualquiera, 1 en los últimos N días, 2 hace más de N días */
    int      days;
    char    *content;     /* texto que tiene que estar adentro (o NULL) */
    gboolean subdirs;     /* entrar en las subcarpetas */
    int      depth;       /* niveles como mucho (0: todos) */
    gboolean hidden;      /* mirar también los ocultos */
    gboolean same_fs;     /* no salir de este disco (como find -xdev) */
} CrowFind;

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
    GtkTreePath *click_path;        /* un solo clic en la vista detallada: dónde se apretó */
    gboolean   click_dragged;       /* … y si después se arrastró (entonces no abre) */
    GtkTreeViewColumn *cols[N_SORTS];
    GtkWidget *label, *label_box, *spinner;
    guint      thumb_idle;          /* pedir las miniaturas de lo visible */
    ViewMode   mode;                /* vista armada en este momento */
    gboolean   detached;            /* listando: el modelo todavía no está en la vista */
    guint      attach_id;           /* conectarlo igual si el listado tarda */
    char      *filter_raw;          /* lo escrito en "Filtrar" (Ctrl+F), o NULL */
    char      *filter_key;          /* lo mismo, en minúsculas y normalizado */
    CrowFind  *find;                /* pestaña de resultados de una búsqueda, o NULL */
    char      *find_status;         /* nota de la búsqueda: "buscando…", "detenida" */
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

    /* terminal de abajo (term.c) */
    GtkWidget      *vpaned, *term_box, *term;
    GPid            term_pid, term_shell;
    gboolean        term_is_vte;
    char           *term_dir;         /* donde creemos que está el shell */
    gint64          term_expect_until;
    guint           term_poll;
    gboolean        term_xfocus;      /* xterm: el foco del teclado (de X) lo tiene la terminal */

    /* filtrar la carpeta (Ctrl+F) */
    GtkWidget      *filterbar, *filter_entry;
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
    gboolean single_click;          /* abrir con un solo clic (como en ROX o KDE) */
    gboolean terminal_follow;       /* la terminal de abajo sigue a la pestaña al navegar */
    int      thumb_max_mb;          /* no hacer miniaturas de archivos más grandes */
    int      archive_format;        /* el último elegido al comprimir */
    int      density;               /* espaciado: 0 compacto, 1 normal, 2 amplio */
    gboolean terminal;              /* terminal abajo (F4) */
    int      terminal_height;
    char    *terminal_font;         /* de la terminal de abajo: familia, estilo y tamaño */
    char    *terminal_fg;           /* color del texto ("#d3d7cf") */
    char    *terminal_bg;           /* color del fondo ("#2e3436") */
    char    *terminal_cmd;          /* la externa (Ctrl+Alt+T); vacío: la primera que haya */
} Prefs;

extern Prefs prefs;
void prefs_load(void);
void prefs_save(void);

/* ---- ventana (window.c) --------------------------------------------- */
CrowWindow *crow_window_new(void);
CrowTab    *crow_window_add_tab(CrowWindow *w, GFile *dir, gboolean switch_to);
CrowTab    *crow_window_add_search(CrowWindow *w, CrowFind *find);
void        crow_windows_files_changed(void);
void        crow_windows_terminal_changed(void);
CrowTab    *crow_window_current_tab(CrowWindow *w);
void        crow_window_close_tab(CrowWindow *w, CrowTab *t);
void        crow_window_tab_changed(CrowWindow *w, CrowTab *t);  /* ubicación o contenido */
void        crow_window_update_status(CrowWindow *w);
void        crow_window_for_each_tab(CrowWindow *w, void (*fn)(CrowTab *));
void        crow_window_set_sort(CrowWindow *w, SortKey key, gboolean desc);
void        crow_window_go(CrowWindow *w, GFile *dir, gboolean new_tab);
void        crow_window_popup(CrowWindow *w, GdkEventButton *ev, gboolean on_item);
void        crow_window_update_actions(CrowWindow *w);

void        crow_window_terminal_shown(CrowWindow *w, gboolean on);

/* ---- terminal (term.c) ---------------------------------------------- */
void     term_toggle(CrowWindow *w);
void     term_set_visible(CrowWindow *w, gboolean on);
void     term_follow(CrowWindow *w, GFile *dir);
void     term_go_here(CrowWindow *w);
gboolean term_key(CrowWindow *w, GdkEventKey *ev);
gboolean term_has_focus(CrowWindow *w);
void     term_destroy(CrowWindow *w);
void     term_open_external(GtkWindow *parent, GFile *dir);
void     term_prefs_dialog(CrowWindow *w);   /* colores y letra */
void     term_window_setup(CrowWindow *w);   /* el foco del teclado con xterm */
void     term_apply(CrowWindow *w);          /* colores y letra nuevos */

/* ---- buscar (search.c) y atajos (shortcuts.c) ------------------------ */
void      find_dialog(CrowWindow *w);
void      find_start(CrowTab *t);
CrowFind *find_copy(const CrowFind *f);
void      find_free(CrowFind *f);
char     *find_describe(const CrowFind *f);
void shortcuts_show(CrowWindow *w);

/* ---- pestañas (tab.c) ----------------------------------------------- */
CrowTab *tab_new(CrowWindow *w, GFile *dir);
CrowTab *tab_new_search(CrowWindow *w, CrowFind *find);   /* se queda con find */
void     tab_set_search(CrowTab *t, CrowFind *find);       /* idem */
GFile   *tab_file(CrowTab *t, const char *name);   /* nombre de la fila -> archivo */
void     tab_find_results(CrowTab *t, GList *infos, const char *status, gboolean done);
void     tab_find_stop(CrowTab *t);
void     tab_find_prune(CrowTab *t);
void     tab_find_renamed(CrowTab *t, GFile *old, GFile *now);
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
char     **tab_selection_types(CrowTab *t);
char    *tab_selection_type(CrowTab *t, gboolean *has_dir, gboolean *has_file);
void     tab_set_filter(CrowTab *t, const char *text);
void     tab_apply_density(CrowTab *t);
int      tab_visible_count(CrowTab *t);

/* ---- abrir con (openwith.c) ----------------------------------------- */
GList    *apps_for_type(const char *type);
GList    *apps_for_types(char **types);
gboolean  launch_with(GtkWindow *parent, GAppInfo *app, GList *files);
GAppInfo *choose_app(GtkWindow *parent, const char *what, const char *type, gboolean *remember);
void      open_with_dialog(GtkWindow *parent, GList *files, const char *type, char **types);

/* ---- nombre bajo el ícono, como en PCManFM (celltext.c) ------------- */
GtkCellRenderer *crow_cell_text_new(void);
gboolean         crow_cell_text_is_cut(GtkCellRenderer *cell, GtkWidget *widget, const char *text);

/* ---- tareas en segundo plano (jobs.c) -------------------------------- */
typedef enum { JOB_COPY, JOB_MOVE, JOB_DELETE, JOB_COMPRESS, JOB_EXTRACT } JobKind;
void     job_start(GtkWindow *parent, JobKind kind, GList *sources, GFile *dest);
void     job_start_archive(GtkWindow *parent, JobKind kind, GList *sources, GFile *dest,
                           int fmt, const char *name);
void     delete_files(GtkWindow *parent, GList *files, gboolean ask);
gboolean jobs_running(void);
void     crow_window_job_done(GtkWindow *win, GFile *dest, GList *names, gboolean long_job);
int      crow_window_count(void);

/* ---- comprimir y extraer (archive.c) -------------------------------- */
void        archive_compress_dialog(GtkWindow *parent, GFile *dir, GList *files);
gboolean    archive_can_extract(GFile *f);
void        archive_extract(GtkWindow *parent, GList *archives, GFile *dest);
void        archive_extract_to_dialog(GtkWindow *parent, GList *archives, GFile *start);
const char *archive_manager_name(void);       /* "Xarchiver", o NULL si no hay */
void        archive_open_in_manager(GtkWindow *parent, GList *files);

/* ---- portapapeles y arrastrar (clip.c) ------------------------------- */
void     clip_set(GList *files, gboolean cut);
void     clip_paste(CrowWindow *w, GFile *dest);
GList   *uris_to_files(const char *const *uris);
void     tab_setup_dnd(CrowTab *t, GtkWidget *view);
GdkDragAction confirm_move(GtkWindow *parent, GList *files, GFile *dest);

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
void       tab_apply_click(CrowTab *t);
int        tab_selection_single(CrowTab *t, char **name, gboolean *is_dir, goffset *size, char **type);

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
