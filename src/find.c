/* find.c - buscar al estilo find, con los resultados en una pestaña
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Una ventanita con los criterios (nombre con comodines o expresión
 * regular, tipo, tamaño, fecha, texto adentro, profundidad...) y una
 * pestaña nueva en vista detallada con lo encontrado. En esa pestaña
 * funciona todo lo de siempre: abrir, copiar, renombrar, borrar, arrastrar.
 *
 * La búsqueda corre en un hilo y deja los resultados en una lista; un
 * temporizador del hilo principal se los pasa a la pestaña de a tandas.
 * El GCancellable de la pestaña es el que corta todo: si la pestaña se
 * cierra, cambia de carpeta o se aprieta Esc, el hilo se entera y termina.
 */
#include <string.h>
#include "crowfiler.h"

#define MAX_RESULTS   50000
#define CONTENT_BUF   65536
#define REGEX_MAX     (16 * 1024 * 1024)   /* texto con regex: archivos de hasta 16 MB */
#define FIND_ATTRS    CROW_LIST_ATTRS ",unix::device"

/* ---- criterios -------------------------------------------------------- */

CrowFind *
find_copy(const CrowFind *f)
{
    CrowFind *c = g_memdup(f, sizeof *f);
    c->root = f->root ? g_object_ref(f->root) : NULL;
    c->name = g_strdup(f->name);
    c->content = g_strdup(f->content);
    return c;
}

void
find_free(CrowFind *f)
{
    if (!f)
        return;
    if (f->root)
        g_object_unref(f->root);
    g_free(f->name);
    g_free(f->content);
    g_free(f);
}

/* Lo que va en el título de la pestaña: "*.pdf", "“hola”", "*.txt “hola”". */
char *
find_describe(const CrowFind *f)
{
    gboolean has_name = f->name && *f->name;
    gboolean has_text = f->content && *f->content;

    if (has_name && has_text)
        return g_strdup_printf("%s “%s”", f->name, f->content);
    if (has_name)
        return g_strdup(f->name);
    if (has_text)
        return g_strdup_printf("“%s”", f->content);
    return g_strdup(_("everything"));
}

/* minúsculas y sin tildes: "Árbol" -> "arbol" */
static char *
fold(const char *str)
{
    char       *n = g_utf8_normalize(str, -1, G_NORMALIZE_NFD);
    char       *low = g_utf8_casefold(n ? n : str, -1);
    GString    *out = g_string_new(NULL);
    const char *p;

    for (p = low; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_type(c) != G_UNICODE_NON_SPACING_MARK)
            g_string_append_unichar(out, c);
    }
    g_free(low);
    g_free(n);
    return g_string_free(out, FALSE);
}

static gboolean
skip_dir(GFile *f)
{
    static const char *skip[] = { "/proc", "/sys", "/dev", "/run" };
    char    *p = g_file_get_path(f);
    gboolean res = FALSE;
    guint    i;

    for (i = 0; p && i < G_N_ELEMENTS(skip); i++)
        if (!strcmp(p, skip[i]))
            res = TRUE;
    g_free(p);
    return res;
}

/* ---- una búsqueda en marcha ------------------------------------------ */

typedef struct {
    int            ref;           /* el hilo y el temporizador */
    GCancellable  *cancel;        /* el de la pestaña */
    CrowFind      *f;
    GPtrArray     *globs;         /* GPatternSpec* */
    GRegex        *name_re;
    char          *needle;        /* texto a buscar adentro (en minúsculas si no importan) */
    gsize          needle_len;
    GRegex        *content_re;
    gint64         size_min, size_max;
    gint64         cutoff;        /* segundos desde 1970 */
    guint32        root_dev;

    GMutex         lock;          /* lo que sigue lo comparten hilo y temporizador */
    GList         *found;         /* GFileInfo*, el más nuevo primero */
    int            n_found, n_errors;
    char          *current;       /* carpeta que se está mirando */
    int            end;           /* 0 buscando, 1 terminó, 2 llegó al límite */
} Run;

static void
run_unref(Run *r)
{
    if (!g_atomic_int_dec_and_test(&r->ref))
        return;
    g_object_unref(r->cancel);
    find_free(r->f);
    g_ptr_array_free(r->globs, TRUE);
    if (r->name_re)
        g_regex_unref(r->name_re);
    if (r->content_re)
        g_regex_unref(r->content_re);
    g_free(r->needle);
    g_list_free_full(r->found, g_object_unref);
    g_free(r->current);
    g_mutex_clear(&r->lock);
    g_free(r);
}

static gboolean
name_matches(Run *r, GFileInfo *i)
{
    const char *dn;
    char       *key;
    gboolean    ok = FALSE;
    guint       k;

    if (r->name_re)
        return g_regex_match(r->name_re, g_file_info_get_display_name(i), 0, NULL);
    if (!r->globs->len)
        return TRUE;
    dn = g_file_info_get_display_name(i);
    key = r->f->match_case ? g_utf8_normalize(dn, -1, G_NORMALIZE_NFC) : fold(dn);
    if (!key)
        key = g_strdup(dn);
    for (k = 0; k < r->globs->len && !ok; k++)
        ok = g_pattern_match_string(g_ptr_array_index(r->globs, k), key);
    g_free(key);
    return ok;
}

/* busca needle en buf; sin distinguir mayúsculas (ASCII) si hace falta */
static gboolean
mem_contains(Run *r, const char *buf, gsize len)
{
    gsize i, j, n = r->needle_len;

    if (len < n)
        return FALSE;
    if (r->f->match_case) {
        for (i = 0; i + n <= len; i++) {
            const char *p = memchr(buf + i, r->needle[0], len - n - i + 1);
            if (!p)
                return FALSE;
            i = p - buf;
            if (!memcmp(p, r->needle, n))
                return TRUE;
        }
        return FALSE;
    }
    for (i = 0; i + n <= len; i++) {
        for (j = 0; j < n; j++)
            if (g_ascii_tolower(buf[i + j]) != r->needle[j])
                break;
        if (j == n)
            return TRUE;
    }
    return FALSE;
}

static gboolean
content_matches(Run *r, GFile *file, goffset size)
{
    GInputStream *in;
    char         *buf;
    gsize         keep = 0;
    gboolean      found = FALSE;

    if (r->content_re) {
        char  *data;
        gsize  len;
        if (size > REGEX_MAX || !g_file_load_contents(file, r->cancel, &data, &len, NULL, NULL))
            return FALSE;
        found = g_regex_match_full(r->content_re, data, len, 0, 0, NULL, NULL);
        g_free(data);
        return found;
    }
    in = G_INPUT_STREAM(g_file_read(file, r->cancel, NULL));
    if (!in)
        return FALSE;
    buf = g_malloc(CONTENT_BUF + r->needle_len);
    for (;;) {
        gssize n = g_input_stream_read(in, buf + keep, CONTENT_BUF, r->cancel, NULL);
        gsize  total;
        if (n <= 0)
            break;
        total = keep + n;
        if (mem_contains(r, buf, total)) {
            found = TRUE;
            break;
        }
        /* lo que puede ser el principio de una coincidencia cortada */
        keep = MIN(r->needle_len - 1, total);
        memmove(buf, buf + total - keep, keep);
    }
    g_free(buf);
    g_input_stream_close(in, NULL, NULL);
    g_object_unref(in);
    return found;
}

static gboolean
matches(Run *r, GFile *file, GFileInfo *i, gboolean is_dir)
{
    CrowFind *f = r->f;
    gboolean  wants_file = f->size_op || (f->content && *f->content);

    if ((f->type == 1 || wants_file) && is_dir)
        return FALSE;
    if (f->type == 2 && !is_dir)
        return FALSE;
    if (!name_matches(r, i))
        return FALSE;
    if (f->size_op) {
        gint64 s = g_file_info_get_size(i);
        if (s < r->size_min || s > r->size_max)
            return FALSE;
    }
    if (f->date_op) {
        GTimeVal tv;
        g_file_info_get_modification_time(i, &tv);
        if (f->date_op == 1 ? tv.tv_sec < r->cutoff : tv.tv_sec >= r->cutoff)
            return FALSE;
    }
    if (f->content && *f->content) {
        if (g_file_info_get_file_type(i) != G_FILE_TYPE_REGULAR)
            return FALSE;
        return content_matches(r, file, g_file_info_get_size(i));
    }
    return TRUE;
}

typedef struct { GFile *dir; int level; } Pending;

static gpointer
find_thread(gpointer data)
{
    Run     *r = data;
    CrowFind *f = r->f;
    GQueue   dirs = G_QUEUE_INIT;
    Pending *p;
    int      end = 1;

    p = g_slice_new(Pending);
    p->dir = g_object_ref(f->root);
    p->level = 0;
    g_queue_push_tail(&dirs, p);

    while ((p = g_queue_pop_head(&dirs))) {
        GFileEnumerator *en = NULL;
        GFileInfo       *i;

        if (!g_cancellable_is_cancelled(r->cancel) && end == 1) {
            g_mutex_lock(&r->lock);
            g_free(r->current);
            r->current = g_file_get_relative_path(f->root, p->dir);
            g_mutex_unlock(&r->lock);
            en = g_file_enumerate_children(p->dir, FIND_ATTRS, G_FILE_QUERY_INFO_NONE, r->cancel, NULL);
            if (!en) {
                g_mutex_lock(&r->lock);
                r->n_errors++;
                g_mutex_unlock(&r->lock);
            }
        }
        while (en && end == 1 && (i = g_file_enumerator_next_file(en, r->cancel, NULL))) {
            GFile   *c = g_file_get_child(p->dir, g_file_info_get_name(i));
            gboolean is_dir = g_file_info_get_file_type(i) == G_FILE_TYPE_DIRECTORY;
            gboolean hidden = g_file_info_get_is_hidden(i) || g_file_info_get_is_backup(i);

            if (hidden && !f->hidden) {   /* ni se muestra ni se entra */
                g_object_unref(i);
                g_object_unref(c);
                continue;
            }
            /* a las subcarpetas; no por los enlaces (evita dar vueltas) */
            if (is_dir && f->subdirs && !g_file_info_get_is_symlink(i) &&
                (f->depth == 0 || p->level + 1 < f->depth) && !skip_dir(c) &&
                (!f->same_fs || !g_file_info_has_attribute(i, G_FILE_ATTRIBUTE_UNIX_DEVICE) ||
                 g_file_info_get_attribute_uint32(i, G_FILE_ATTRIBUTE_UNIX_DEVICE) == r->root_dev)) {
                Pending *q = g_slice_new(Pending);
                q->dir = g_object_ref(c);
                q->level = p->level + 1;
                g_queue_push_tail(&dirs, q);
            }
            if (matches(r, c, i, is_dir)) {
                char *rel = g_file_get_relative_path(f->root, c);
                if (rel) {
                    g_file_info_set_name(i, rel);
                    g_mutex_lock(&r->lock);
                    r->found = g_list_prepend(r->found, g_object_ref(i));
                    if (++r->n_found >= MAX_RESULTS)
                        end = 2;
                    g_mutex_unlock(&r->lock);
                    g_free(rel);
                }
            }
            g_object_unref(i);
            g_object_unref(c);
        }
        if (en)
            g_object_unref(en);
        g_object_unref(p->dir);
        g_slice_free(Pending, p);
    }
    g_mutex_lock(&r->lock);
    r->end = end;
    g_mutex_unlock(&r->lock);
    run_unref(r);
    return NULL;
}

/* ---- de vuelta en el hilo principal ----------------------------------- */

static gboolean
deliver(gpointer data)
{
    Run     *r = data;
    CrowTab *t = g_cancellable_is_cancelled(r->cancel) ? NULL
                 : g_object_get_data(G_OBJECT(r->cancel), "tab");
    GList   *got;
    char    *status, *where;
    int      errors, end;

    if (!t) {   /* la pestaña se cerró, cambió de carpeta o se detuvo */
        run_unref(r);
        return FALSE;
    }
    g_mutex_lock(&r->lock);
    got = g_list_reverse(r->found);
    r->found = NULL;
    errors = r->n_errors;
    end = r->end;
    where = r->current && *r->current ? g_filename_display_name(r->current) : NULL;
    g_mutex_unlock(&r->lock);

    /* va entre paréntesis después de "120 encontrados" */
    if (!end)
        status = where ? g_strdup_printf(_("searching in %s…"), where) : g_strdup(_("searching…"));
    else if (end == 2)
        status = g_strdup_printf(_("the search stops at %d"), MAX_RESULTS);
    else if (errors)
        status = g_strdup_printf(ngettext("%d folder could not be read",
                                          "%d folders could not be read", errors), errors);
    else
        status = NULL;

    tab_find_results(t, got, status, end != 0);
    g_list_free_full(got, g_object_unref);
    g_free(status);
    g_free(where);
    if (end) {
        run_unref(r);
        return FALSE;
    }
    return TRUE;
}

static void
add_glob(Run *r, const char *pat)
{
    char *s = g_strstrip(g_strdup(pat)), *key, *glob;

    if (!*s) {
        g_free(s);
        return;
    }
    key = r->f->match_case ? g_utf8_normalize(s, -1, G_NORMALIZE_NFC) : fold(s);
    if (!key)
        key = g_strdup(s);
    /* sin comodines es "el nombre contiene", como el filtro */
    glob = strpbrk(key, "*?") ? g_strdup(key) : g_strdup_printf("*%s*", key);
    g_ptr_array_add(r->globs, g_pattern_spec_new(glob));
    g_free(glob);
    g_free(key);
    g_free(s);
}

static const gint64 units[] = { 1, 1024, 1024 * 1024, 1024 * 1024 * 1024 };

/* Arranca la búsqueda de la pestaña (la llama load(), con t->cancel nuevo). */
void
find_start(CrowTab *t)
{
    Run       *r = g_new0(Run, 1);
    CrowFind  *f = find_copy(t->find);
    GFileInfo *ri;
    GThread   *th;

    r->ref = 2;
    r->cancel = g_object_ref(t->cancel);
    r->f = f;
    r->globs = g_ptr_array_new_with_free_func((GDestroyNotify)g_pattern_spec_free);
    g_mutex_init(&r->lock);

    if (f->name && *f->name) {
        if (f->regex) {
            r->name_re = g_regex_new(f->name, (f->match_case ? 0 : G_REGEX_CASELESS) | G_REGEX_OPTIMIZE,
                                     0, NULL);
            if (!r->name_re)   /* el diálogo ya lo revisó; por las dudas, no encuentra nada */
                r->name_re = g_regex_new("(?!)", 0, 0, NULL);
        } else {
            char **pats = g_strsplit(f->name, ";", -1), **q;
            for (q = pats; *q; q++)
                add_glob(r, *q);
            g_strfreev(pats);
        }
    }
    if (f->content && *f->content) {
        if (f->regex) {
            r->content_re = g_regex_new(f->content,
                                        (f->match_case ? 0 : G_REGEX_CASELESS) | G_REGEX_RAW |
                                        G_REGEX_MULTILINE | G_REGEX_OPTIMIZE, 0, NULL);
            if (!r->content_re)
                r->content_re = g_regex_new("(?!)", G_REGEX_RAW, 0, NULL);
        } else {
            r->needle = f->match_case ? g_strdup(f->content) : g_ascii_strdown(f->content, -1);
            r->needle_len = strlen(r->needle);
        }
    }
    r->size_min = 0;
    r->size_max = G_MAXINT64;
    if (f->size_op) {
        gint64 v = (gint64)(f->size_val * units[CLAMP(f->size_unit, 0, 3)]);
        if (f->size_op == 1)
            r->size_min = v;
        else
            r->size_max = v;
    }
    if (f->date_op) {
        GTimeVal now;
        g_get_current_time(&now);
        r->cutoff = now.tv_sec - (gint64)f->days * 86400;
    }
    ri = g_file_query_info(f->root, G_FILE_ATTRIBUTE_UNIX_DEVICE, G_FILE_QUERY_INFO_NONE, NULL, NULL);
    if (ri) {
        r->root_dev = g_file_info_get_attribute_uint32(ri, G_FILE_ATTRIBUTE_UNIX_DEVICE);
        g_object_unref(ri);
    }

    g_timeout_add(150, deliver, r);
    th = g_thread_new("crow-find", find_thread, r);
    g_thread_unref(th);
}

/* ---- la ventanita ----------------------------------------------------- */

static CrowFind *last;   /* la búsqueda anterior, para empezar desde ahí */

static GtkWidget *
row_label(GtkWidget *table, const char *text, GtkWidget *target, int row)
{
    GtkWidget *l = gtk_label_new_with_mnemonic(text);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), target);
    gtk_table_attach(GTK_TABLE(table), l, 0, 1, row, row + 1, GTK_FILL, GTK_FILL, 0, 0);
    return l;
}

static GtkWidget *
combo(const char *first, ...)
{
    GtkWidget  *c = gtk_combo_box_new_text();
    const char *s;
    va_list     ap;

    va_start(ap, first);
    for (s = first; s; s = va_arg(ap, const char *))
        gtk_combo_box_append_text(GTK_COMBO_BOX(c), s);
    va_end(ap);
    return c;
}

typedef struct {
    GtkWidget *size_op, *size_val, *size_unit, *date_op, *days, *subdirs, *depth;
} Sens;

static void
update_sensitive(GtkWidget *any, Sens *s)
{
    gboolean sz = gtk_combo_box_get_active(GTK_COMBO_BOX(s->size_op)) > 0;
    gboolean dt = gtk_combo_box_get_active(GTK_COMBO_BOX(s->date_op)) > 0;
    gtk_widget_set_sensitive(s->size_val, sz);
    gtk_widget_set_sensitive(s->size_unit, sz);
    gtk_widget_set_sensitive(s->days, dt);
    gtk_widget_set_sensitive(s->depth, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s->subdirs)));
}

static gboolean
check_regex(GtkWindow *parent, const char *pat, gboolean raw)
{
    GError *err = NULL;
    GRegex *re;

    if (!pat || !*pat)
        return TRUE;
    re = g_regex_new(pat, raw ? G_REGEX_RAW : 0, 0, &err);
    if (re) {
        g_regex_unref(re);
        return TRUE;
    }
    error_dialog(parent, _("The regular expression is not valid"), err->message);
    g_error_free(err);
    return FALSE;
}

void
find_dialog(CrowWindow *w)
{
    CrowTab   *t = crow_window_current_tab(w);
    GtkWidget *d, *table, *where, *name, *regex, *mcase, *text, *type, *hb, *hidden, *samefs, *lbl;
    GtkWidget *sbox, *dbox, *depthbox;
    Sens       s;
    CrowFind   init = { 0 };
    const char *filter;
    int        row = 0;

    if (!t)
        return;
    /* desde dónde: la carpeta de la pestaña (o donde buscó, si es una búsqueda) */
    if (last)
        init = *last;
    else {
        init.subdirs = TRUE;
        init.size_val = 1;
        init.size_unit = 2;
        init.days = 7;
    }
    init.root = t->dir;
    filter = gtk_entry_get_text(GTK_ENTRY(w->filter_entry));
    if (!t->find && filter && *filter && gtk_widget_get_visible(w->filterbar)) {
        init.name = (char *)filter;   /* lo que se estaba filtrando */
        init.regex = FALSE;
    }

    d = gtk_dialog_new_with_buttons(_("Search Files"), GTK_WINDOW(w->win),
                                    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT | GTK_DIALOG_NO_SEPARATOR,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, NULL);
    lbl = gtk_button_new_with_mnemonic(_("_Search"));   /* el de stock no siempre viene traducido */
    gtk_button_set_image(GTK_BUTTON(lbl), gtk_image_new_from_stock(GTK_STOCK_FIND, GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_can_default(lbl, TRUE);
    gtk_dialog_add_action_widget(GTK_DIALOG(d), lbl, GTK_RESPONSE_OK);
    gtk_widget_show(lbl);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_window_set_resizable(GTK_WINDOW(d), FALSE);

    table = gtk_table_new(9, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(table), 6);
    gtk_table_set_col_spacings(GTK_TABLE(table), 12);
    gtk_container_set_border_width(GTK_CONTAINER(table), 10);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), table, TRUE, TRUE, 0);

    /* dónde */
    where = gtk_file_chooser_button_new(_("Search in"), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(where), FALSE);
    gtk_file_chooser_set_current_folder_file(GTK_FILE_CHOOSER(where), init.root, NULL);
    row_label(table, _("Search _in:"), where, row);
    gtk_table_attach(GTK_TABLE(table), where, 1, 2, row, row + 1, GTK_EXPAND | GTK_FILL, 0, 0, 0);
    row++;

    /* nombre */
    name = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(name), TRUE);
    gtk_entry_set_width_chars(GTK_ENTRY(name), 34);
    if (init.name)
        gtk_entry_set_text(GTK_ENTRY(name), init.name);
    gtk_widget_set_tooltip_text(name, _("Part of the name, or wildcards: *.pdf, photo??.jpg. "
                                        "Several patterns separated by ; (*.jpg; *.png). "
                                        "Empty: any name."));
    row_label(table, _("_Name:"), name, row);
    gtk_table_attach(GTK_TABLE(table), name, 1, 2, row, row + 1, GTK_EXPAND | GTK_FILL, 0, 0, 0);
    row++;

    /* texto adentro */
    text = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(text), TRUE);
    if (init.content)
        gtk_entry_set_text(GTK_ENTRY(text), init.content);
    gtk_widget_set_tooltip_text(text, _("Only files that contain this text, like grep. "
                                        "Empty: don't look inside the files."));
    row_label(table, _("Containing _text:"), text, row);
    gtk_table_attach(GTK_TABLE(table), text, 1, 2, row, row + 1, GTK_EXPAND | GTK_FILL, 0, 0, 0);
    row++;

    hb = gtk_hbox_new(FALSE, 12);
    regex = gtk_check_button_new_with_mnemonic(_("Regular e_xpression"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(regex), init.regex);
    gtk_widget_set_tooltip_text(regex, _("The name and the text are regular expressions "
                                         "(like find -regex and grep -E)"));
    mcase = gtk_check_button_new_with_mnemonic(_("_Match case"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(mcase), init.match_case);
    gtk_widget_set_tooltip_text(mcase, _("Without it, “arbol” also finds “Árbol”"));
    gtk_box_pack_start(GTK_BOX(hb), regex, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), mcase, FALSE, FALSE, 0);
    gtk_table_attach(GTK_TABLE(table), hb, 1, 2, row, row + 1, GTK_FILL, 0, 0, 0);
    row++;

    /* tipo */
    type = combo(_("Files and folders"), _("Files only"), _("Folders only"), NULL);
    gtk_combo_box_set_active(GTK_COMBO_BOX(type), init.type);
    row_label(table, _("T_ype:"), type, row);
    gtk_table_attach(GTK_TABLE(table), type, 1, 2, row, row + 1, GTK_FILL, 0, 0, 0);
    row++;

    /* tamaño */
    sbox = gtk_hbox_new(FALSE, 6);
    s.size_op = combo(_("Any"), _("At least"), _("At most"), NULL);
    gtk_combo_box_set_active(GTK_COMBO_BOX(s.size_op), init.size_op);
    s.size_val = gtk_spin_button_new_with_range(0, 1e6, 1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s.size_val), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s.size_val), init.size_val);
    gtk_entry_set_activates_default(GTK_ENTRY(s.size_val), TRUE);
    s.size_unit = combo(_("bytes"), "KB", "MB", "GB", NULL);
    gtk_combo_box_set_active(GTK_COMBO_BOX(s.size_unit), init.size_unit);
    gtk_box_pack_start(GTK_BOX(sbox), s.size_op, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sbox), s.size_val, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sbox), s.size_unit, FALSE, FALSE, 0);
    row_label(table, _("Si_ze:"), s.size_op, row);
    gtk_table_attach(GTK_TABLE(table), sbox, 1, 2, row, row + 1, GTK_FILL, 0, 0, 0);
    row++;

    /* fecha */
    dbox = gtk_hbox_new(FALSE, 6);
    s.date_op = combo(_("Any time"), _("In the last"), _("More than"), NULL);
    gtk_combo_box_set_active(GTK_COMBO_BOX(s.date_op), init.date_op);
    s.days = gtk_spin_button_new_with_range(0, 36500, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s.days), init.days);
    gtk_entry_set_activates_default(GTK_ENTRY(s.days), TRUE);
    lbl = gtk_label_new(_("days ago"));
    gtk_box_pack_start(GTK_BOX(dbox), s.date_op, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(dbox), s.days, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(dbox), lbl, FALSE, FALSE, 0);
    row_label(table, _("_Modified:"), s.date_op, row);
    gtk_table_attach(GTK_TABLE(table), dbox, 1, 2, row, row + 1, GTK_FILL, 0, 0, 0);
    row++;

    /* hasta dónde */
    depthbox = gtk_hbox_new(FALSE, 6);
    s.subdirs = gtk_check_button_new_with_mnemonic(_("_Subfolders, up to"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(s.subdirs), init.subdirs);
    s.depth = gtk_spin_button_new_with_range(0, 99, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s.depth), init.depth);
    gtk_widget_set_tooltip_text(s.depth, _("Levels below the folder (0: all), like find -maxdepth"));
    gtk_entry_set_activates_default(GTK_ENTRY(s.depth), TRUE);
    lbl = gtk_label_new(_("levels (0: all)"));
    gtk_box_pack_start(GTK_BOX(depthbox), s.subdirs, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(depthbox), s.depth, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(depthbox), lbl, FALSE, FALSE, 0);
    gtk_table_attach(GTK_TABLE(table), depthbox, 1, 2, row, row + 1, GTK_FILL, 0, 0, 0);
    row++;

    hb = gtk_hbox_new(FALSE, 12);
    hidden = gtk_check_button_new_with_mnemonic(_("Include _hidden"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(hidden), init.hidden);
    samefs = gtk_check_button_new_with_mnemonic(_("Stay on this _disk"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(samefs), init.same_fs);
    gtk_widget_set_tooltip_text(samefs, _("Don't go into other mounted disks, like find -xdev"));
    gtk_box_pack_start(GTK_BOX(hb), hidden, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), samefs, FALSE, FALSE, 0);
    gtk_table_attach(GTK_TABLE(table), hb, 1, 2, row, row + 1, GTK_FILL, 0, 0, 0);

    g_signal_connect(s.size_op, "changed", G_CALLBACK(update_sensitive), &s);
    g_signal_connect(s.date_op, "changed", G_CALLBACK(update_sensitive), &s);
    g_signal_connect(s.subdirs, "toggled", G_CALLBACK(update_sensitive), &s);
    update_sensitive(NULL, &s);

    gtk_widget_show_all(table);
    gtk_widget_grab_focus(name);

    for (;;) {
        CrowFind *f;
        GFile    *root;

        if (gtk_dialog_run(GTK_DIALOG(d)) != GTK_RESPONSE_OK)
            break;
        root = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(where));
        f = g_new0(CrowFind, 1);
        f->root = root ? root : g_object_ref(t->dir);
        f->name = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(name))));
        f->content = g_strdup(gtk_entry_get_text(GTK_ENTRY(text)));
        f->regex = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(regex));
        f->match_case = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(mcase));
        f->type = gtk_combo_box_get_active(GTK_COMBO_BOX(type));
        f->size_op = gtk_combo_box_get_active(GTK_COMBO_BOX(s.size_op));
        f->size_val = gtk_spin_button_get_value(GTK_SPIN_BUTTON(s.size_val));
        f->size_unit = gtk_combo_box_get_active(GTK_COMBO_BOX(s.size_unit));
        f->date_op = gtk_combo_box_get_active(GTK_COMBO_BOX(s.date_op));
        f->days = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(s.days));
        f->subdirs = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s.subdirs));
        f->depth = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(s.depth));
        f->hidden = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(hidden));
        f->same_fs = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(samefs));

        if (f->regex && (!check_regex(GTK_WINDOW(d), f->name, FALSE) ||
                         !check_regex(GTK_WINDOW(d), f->content, TRUE))) {
            find_free(f);
            continue;
        }
        find_free(last);
        last = find_copy(f);
        gtk_widget_destroy(d);
        crow_window_add_search(w, f);
        return;
    }
    gtk_widget_destroy(d);
}
