/* main.c - CrowFiler: administrador de archivos liviano en GTK2
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Este programa es software libre: podés redistribuirlo y/o modificarlo
 * bajo los términos de la Licencia Pública General GNU publicada por la
 * Free Software Foundation, versión 3 o (a tu elección) cualquier
 * versión posterior. Se distribuye SIN NINGUNA GARANTÍA. Ver COPYING.
 */
#include <locale.h>
#include "crowfiler.h"
#include "tbstyle.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share"
#endif
#ifndef LOCALEDIR
#define LOCALEDIR DATADIR "/locale"
#endif

static void
usage(const char *prog)
{
    g_print(_("Usage: %s [FOLDER ...]\n\n"
              "Opens each folder in its own tab (your home folder if none is given).\n"
              "A file opens its folder with the file selected.\n"), prog);
}

int
main(int argc, char **argv)
{
    CrowWindow *w;
    int         i, tabs = 0;

    setlocale(LC_ALL, "");
    /* sin instalar (./crowfiler desde el código) usa las traducciones de ./locale */
    if (g_file_test("locale/es/LC_MESSAGES/crowfiler.mo", G_FILE_TEST_EXISTS) &&
        !g_file_test(LOCALEDIR "/es/LC_MESSAGES/crowfiler.mo", G_FILE_TEST_EXISTS))
        bindtextdomain(GETTEXT_PACKAGE, "locale");
    else
        bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);

    for (i = 1; i < argc; i++) {
        if (g_str_equal(argv[i], "-h") || g_str_equal(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        }
        if (g_str_equal(argv[i], "-v") || g_str_equal(argv[i], "--version")) {
            g_print("%s %s\n", CROW_NAME, CROW_VERSION);
            return 0;
        }
    }

    gtk_init(&argc, &argv);
    tbstyle_init("crowfiler");   /* barra normal o compacta */
    g_set_application_name(CROW_NAME);
    g_set_prgname("crowfiler");

    /* Ícono: el instalado, o el de ./data/icons si se ejecuta sin instalar */
    gtk_icon_theme_append_search_path(gtk_icon_theme_get_default(), DATADIR "/icons");
    gtk_icon_theme_append_search_path(gtk_icon_theme_get_default(), "data/icons");
    gtk_window_set_default_icon_name("crowfiler");

    prefs_load();
    thumbs_init();
    w = crow_window_new();

    for (i = 1; i < argc; i++) {
        GFile    *f = g_file_new_for_commandline_arg(argv[i]);
        GFileType ft = g_file_query_file_type(f, G_FILE_QUERY_INFO_NONE, NULL);

        if (ft == G_FILE_TYPE_REGULAR || ft == G_FILE_TYPE_SPECIAL) {
            GFile *parent = g_file_get_parent(f);
            if (parent) {
                CrowTab *t = crow_window_add_tab(w, parent, tabs == 0);
                g_free(t->select_after);
                t->select_after = g_file_get_basename(f);
                g_object_unref(parent);
                tabs++;
            }
        } else {
            crow_window_add_tab(w, f, tabs == 0);
            tabs++;
        }
        g_object_unref(f);
    }
    if (tabs == 0) {
        GFile *home = g_file_new_for_path(g_get_home_dir());
        crow_window_add_tab(w, home, TRUE);
        g_object_unref(home);
    }
    gtk_widget_show(w->win);
    gtk_main();
    return 0;
}
