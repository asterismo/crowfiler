/* celltext.c - el nombre debajo del ícono, como en PCManFM
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Un GtkCellRendererText que corta el nombre en N renglones con «…» al
 * final (el GTK2 de serie no sabe limitar renglones), sin el guion que
 * Pango agrega al partir palabras («worldradiopla-yer»), centrado y con
 * el fondo de selección solo detrás del texto. El nombre completo sale
 * como tooltip y en la barra de estado.
 */
#include <string.h>
#include "crowfiler.h"

typedef struct {
    GtkCellRendererText parent;
    int                 max_lines;
} CrowCellText;

typedef struct {
    GtkCellRendererTextClass parent_class;
} CrowCellTextClass;

enum { PROP_0, PROP_MAX_LINES };

G_DEFINE_TYPE(CrowCellText, crow_cell_text, GTK_TYPE_CELL_RENDERER_TEXT)

#define CROW_CELL_TEXT(o) ((CrowCellText *)(o))

static PangoLayout *
make_layout(GtkCellRenderer *cell, GtkWidget *widget, const char *text, int *wrap_out)
{
    CrowCellText  *self = CROW_CELL_TEXT(cell);
    PangoLayout   *layout = gtk_widget_create_pango_layout(widget, text ? text : "");
    PangoWrapMode  wrap_mode;
    PangoAlignment align;
    int            wrap_width;

    g_object_get(cell, "wrap-mode", &wrap_mode, "wrap-width", &wrap_width,
                 "alignment", &align, NULL);
    pango_layout_set_alignment(layout, align);
    pango_layout_set_auto_dir(layout, TRUE);
    if (wrap_width > 0) {
        pango_layout_set_width(layout, wrap_width * PANGO_SCALE);
        pango_layout_set_wrap(layout, wrap_mode);
        if (self->max_lines > 0) {
            pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
            pango_layout_set_height(layout, -self->max_lines);   /* negativo: renglones */
        }
    } else {
        pango_layout_set_width(layout, -1);
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_NONE);
    }
#if PANGO_VERSION_CHECK(1, 44, 0)
    {   /* "Screenshot_2026-12" / "-08.png", no "Screenshot_2026-1-" / "2-08.png" */
        PangoAttrList *attrs = pango_attr_list_new();
        pango_attr_list_insert(attrs, pango_attr_insert_hyphens_new(FALSE));
        pango_layout_set_attributes(layout, attrs);
        pango_attr_list_unref(attrs);
    }
#endif
    if (wrap_out)
        *wrap_out = wrap_width;
    return layout;
}

static void
measure(GtkCellRenderer *cell, GtkWidget *widget, PangoLayout *layout, int wrap_width,
        GdkRectangle *area, int *x_off, int *y_off, int *w, int *h, int *tw_out)
{
    int   tw, th, xpad, ypad;
    float xalign, yalign;

    pango_layout_get_pixel_size(layout, &tw, &th);
    if (tw_out)
        *tw_out = tw;
    gtk_cell_renderer_get_padding(cell, &xpad, &ypad);
    gtk_cell_renderer_get_alignment(cell, &xalign, &yalign);
    if (wrap_width > 0)
        tw = wrap_width;   /* todas las celdas del mismo ancho: grilla pareja */
    if (w)
        *w = tw + 2 * xpad;
    if (h)
        *h = th + 2 * ypad;
    if (area) {
        if (x_off) {
            *x_off = (gtk_widget_get_direction(widget) == GTK_TEXT_DIR_RTL ? 1.0 - xalign : xalign)
                     * (area->width - (tw + 2 * xpad));
            *x_off = MAX(*x_off, 0);
        }
        if (y_off) {
            *y_off = yalign * (area->height - (th + 2 * ypad));
            *y_off = MAX(*y_off, 0);
        }
    } else {
        if (x_off)
            *x_off = 0;
        if (y_off)
            *y_off = 0;
    }
}

static void
crow_cell_text_get_size(GtkCellRenderer *cell, GtkWidget *widget, GdkRectangle *area,
                        int *x_off, int *y_off, int *w, int *h)
{
    char        *text = NULL;
    int          wrap;
    PangoLayout *layout;

    g_object_get(cell, "text", &text, NULL);
    layout = make_layout(cell, widget, text, &wrap);
    measure(cell, widget, layout, wrap, area, x_off, y_off, w, h, NULL);
    g_object_unref(layout);
    g_free(text);
}

static void
crow_cell_text_render(GtkCellRenderer *cell, GdkDrawable *window, GtkWidget *widget,
                      GdkRectangle *background, GdkRectangle *area, GdkRectangle *expose,
                      GtkCellRendererState flags)
{
    char        *text = NULL;
    int          wrap, x_off, y_off, w, h, tw, xpad, ypad, inset;
    PangoLayout *layout;
    GtkStyle    *style = gtk_widget_get_style(widget);
    GtkStateType state = GTK_STATE_NORMAL;
    PangoAlignment align;

    g_object_get(cell, "text", &text, "alignment", &align, NULL);
    layout = make_layout(cell, widget, text, &wrap);
    measure(cell, widget, layout, wrap, area, &x_off, &y_off, &w, &h, &tw);
    gtk_cell_renderer_get_padding(cell, &xpad, &ypad);
    /* el texto centrado ocupa tw dentro del ancho fijo: el fondo de
     * selección va justo detrás de él, como en PCManFM */
    inset = (wrap > 0 && align == PANGO_ALIGN_CENTER) ? (wrap - tw) / 2 : 0;

    if (flags & GTK_CELL_RENDERER_SELECTED) {
        cairo_t *cr = gdk_cairo_create(window);
        state = (flags & GTK_CELL_RENDERER_INSENSITIVE) ? GTK_STATE_INSENSITIVE
              : gtk_widget_has_focus(widget) ? GTK_STATE_SELECTED : GTK_STATE_ACTIVE;
        if (expose) {
            gdk_cairo_rectangle(cr, expose);
            cairo_clip(cr);
        }
        gdk_cairo_set_source_color(cr, &style->base[state]);
        cairo_rectangle(cr, area->x + x_off + inset, area->y + y_off, tw + 2 * xpad, h);
        cairo_fill(cr);
        cairo_destroy(cr);
    }
    gtk_paint_layout(style, window, state, TRUE, expose, widget, "cellrenderertext",
                     area->x + x_off + xpad, area->y + y_off + ypad, layout);
    if (flags & GTK_CELL_RENDERER_FOCUSED)
        gtk_paint_focus(style, window, state, background, widget, "icon_view",
                        area->x + x_off + inset, area->y + y_off, tw + 2 * xpad, h);
    g_object_unref(layout);
    g_free(text);
}

static void
crow_cell_text_set_property(GObject *o, guint id, const GValue *v, GParamSpec *ps)
{
    if (id == PROP_MAX_LINES)
        CROW_CELL_TEXT(o)->max_lines = g_value_get_int(v);
    else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(o, id, ps);
}

static void
crow_cell_text_get_property(GObject *o, guint id, GValue *v, GParamSpec *ps)
{
    if (id == PROP_MAX_LINES)
        g_value_set_int(v, CROW_CELL_TEXT(o)->max_lines);
    else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(o, id, ps);
}

static void
crow_cell_text_class_init(CrowCellTextClass *klass)
{
    GObjectClass         *oc = G_OBJECT_CLASS(klass);
    GtkCellRendererClass *cc = GTK_CELL_RENDERER_CLASS(klass);

    oc->set_property = crow_cell_text_set_property;
    oc->get_property = crow_cell_text_get_property;
    cc->get_size = crow_cell_text_get_size;
    cc->render = crow_cell_text_render;
    g_object_class_install_property(oc, PROP_MAX_LINES,
        g_param_spec_int("max-lines", "max-lines", "max-lines", 0, 20, 2, G_PARAM_READWRITE));
}

static void
crow_cell_text_init(CrowCellText *self)
{
    self->max_lines = 2;
}

/* ¿El nombre no entra entero? (para mostrarlo como tooltip) */
gboolean
crow_cell_text_is_cut(GtkCellRenderer *cell, GtkWidget *widget, const char *text)
{
    PangoLayout *layout = make_layout(cell, widget, text, NULL);
    gboolean     cut = pango_layout_is_ellipsized(layout);
    g_object_unref(layout);
    return cut;
}

GtkCellRenderer *
crow_cell_text_new(void)
{
    return g_object_new(crow_cell_text_get_type(), NULL);
}
