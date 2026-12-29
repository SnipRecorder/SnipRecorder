#include "recording_frame.hpp"

#include "ui.hpp"

#include <algorithm>
#include <cmath>

#ifdef SNIP_HAS_X11
#include <gdk/x11/gdkx.h>
#include <X11/Xlib.h>
#endif

namespace snip {

namespace {

struct _SnipBorderWidget {
    GtkWidget parent_instance;
    float rx, ry, rw, rh;
    bool full_window;
};

G_DECLARE_FINAL_TYPE(SnipBorderWidget, snip_border_widget, SNIP, BORDER_WIDGET, GtkWidget)
G_DEFINE_TYPE(SnipBorderWidget, snip_border_widget, GTK_TYPE_WIDGET)

static void snip_border_widget_snapshot(GtkWidget* widget, GtkSnapshot* snapshot) {
    auto* self = SNIP_BORDER_WIDGET(widget);
    float w = static_cast<float>(gtk_widget_get_width(widget));
    float h = static_cast<float>(gtk_widget_get_height(widget));
    if (w <= 0.0f || h <= 0.0f) return;

    const float thick = 3.0f;
    // Draw the dashed border OUTSIDE the cropped recording region so it is
    // visible on screen while recording, yet cropped OUT of the recorded video!
    float bx = self->full_window ? 0.0f : std::max(0.0f, self->rx * w - thick);
    float by = self->full_window ? 0.0f : std::max(0.0f, self->ry * h - thick);
    float bw = self->full_window ? w : std::min(w - bx, self->rw * w + thick * 2.0f);
    float bh = self->full_window ? h : std::min(h - by, self->rh * h + thick * 2.0f);

    const float dash = 14.0f;
    const float gap = 6.0f;
    auto accent = parse_rgba(palette().accent, 1.0f);
    graphene_rect_t r;

    for (float x = bx; x < bx + bw; x += dash + gap) {
        float dw = std::min(dash, bx + bw - x);
        graphene_rect_init(&r, x, by, dw, thick);
        gtk_snapshot_append_color(snapshot, &accent, &r);
        graphene_rect_init(&r, x, by + bh - thick, dw, thick);
        gtk_snapshot_append_color(snapshot, &accent, &r);
    }
    for (float y = by; y < by + bh; y += dash + gap) {
        float dh = std::min(dash, by + bh - y);
        graphene_rect_init(&r, bx, y, thick, dh);
        gtk_snapshot_append_color(snapshot, &accent, &r);
        graphene_rect_init(&r, bx + bw - thick, y, thick, dh);
        gtk_snapshot_append_color(snapshot, &accent, &r);
    }
}

static void snip_border_widget_class_init(SnipBorderWidgetClass* klass) {
    GTK_WIDGET_CLASS(klass)->snapshot = snip_border_widget_snapshot;
}

static void snip_border_widget_init(SnipBorderWidget* self) {
    self->rx = self->ry = 0.0f;
    self->rw = self->rh = 1.0f;
    self->full_window = true;
}

} // namespace

RecordingFrame::~RecordingFrame() {
    hide();
}

void RecordingFrame::show(const Rect& area, int source_w, int source_h) {
    hide();

    window_ = gtk_window_new();
    gtk_widget_add_css_class(window_, "snip-frame");
    gtk_window_set_decorated(GTK_WINDOW(window_), FALSE);
    gtk_widget_set_can_focus(window_, FALSE);
    gtk_window_set_title(GTK_WINDOW(window_), "Snip Recorder Border");

    auto* border = SNIP_BORDER_WIDGET(g_object_new(snip_border_widget_get_type(), nullptr));

    if (is_wayland()) {
        // IMPORTANT: Use maximize() instead of fullscreen()!
        // GNOME Mutter places an opaque black backdrop behind fullscreen Wayland
        // windows even when transparent; maximized transparent windows stay see-through.
        border->full_window = false;
        float sw = static_cast<float>(std::max(1, source_w));
        float sh = static_cast<float>(std::max(1, source_h));
        border->rx = static_cast<float>(area.x) / sw;
        border->ry = static_cast<float>(area.y) / sh;
        border->rw = static_cast<float>(area.w) / sw;
        border->rh = static_cast<float>(area.h) / sh;
        gtk_window_maximize(GTK_WINDOW(window_));
    } else {
        border->full_window = true;
        int bx = std::max(0, area.x - 3);
        int by = std::max(0, area.y - 3);
        int bw = (area.x + area.w + 3) - bx;
        int bh = (area.y + area.h + 3) - by;
        if (source_w > 0) bw = std::min(bw, source_w - bx);
        if (source_h > 0) bh = std::min(bh, source_h - by);
        gtk_window_set_default_size(GTK_WINDOW(window_), bw, bh);
#ifdef SNIP_HAS_X11
        struct FrameGeom { int x, y, w, h; };
        auto* fg = new FrameGeom{bx, by, bw, bh};
        g_object_set_data_full(G_OBJECT(window_), "snip-frame-geom", fg, [](gpointer p) {
            delete static_cast<FrameGeom*>(p);
        });
        g_signal_connect(window_, "realize", G_CALLBACK(+[](GtkWidget* w, gpointer) {
            auto* g = static_cast<FrameGeom*>(g_object_get_data(G_OBJECT(w), "snip-frame-geom"));
            GdkSurface* surf = gtk_native_get_surface(GTK_NATIVE(w));
            if (!g || !surf || !GDK_IS_X11_SURFACE(surf)) return;
            GdkDisplay* disp = gdk_surface_get_display(surf);
            if (!GDK_IS_X11_DISPLAY(disp)) return;
            Display* xdisp = gdk_x11_display_get_xdisplay(disp);
            Window xid = gdk_x11_surface_get_xid(surf);
            XSetWindowAttributes attrs{};
            attrs.override_redirect = True;
            XChangeWindowAttributes(xdisp, xid, CWOverrideRedirect, &attrs);
            XMoveResizeWindow(xdisp, xid, g->x, g->y,
                              static_cast<unsigned int>(g->w), static_cast<unsigned int>(g->h));
        }), nullptr);
        g_signal_connect(window_, "map", G_CALLBACK(+[](GtkWidget* w, gpointer) {
            auto* g = static_cast<FrameGeom*>(g_object_get_data(G_OBJECT(w), "snip-frame-geom"));
            GdkSurface* surf = gtk_native_get_surface(GTK_NATIVE(w));
            if (!g || !surf || !GDK_IS_X11_SURFACE(surf)) return;
            GdkDisplay* disp = gdk_surface_get_display(surf);
            if (!GDK_IS_X11_DISPLAY(disp)) return;
            Display* xdisp = gdk_x11_display_get_xdisplay(disp);
            Window xid = gdk_x11_surface_get_xid(surf);
            XMoveResizeWindow(xdisp, xid, g->x, g->y,
                              static_cast<unsigned int>(g->w), static_cast<unsigned int>(g->h));
            XRaiseWindow(xdisp, xid);
            XFlush(xdisp);
        }), nullptr);
#endif
    }

    gtk_window_set_child(GTK_WINDOW(window_), GTK_WIDGET(border));
    gtk_window_present(GTK_WINDOW(window_));

    // Set an empty input region so mouse clicks pass right through the border window
    if (GdkSurface* surf = gtk_native_get_surface(GTK_NATIVE(window_))) {
        cairo_region_t* empty = cairo_region_create();
        gdk_surface_set_input_region(surf, empty);
        cairo_region_destroy(empty);
    }
}

void RecordingFrame::hide() {
    if (window_) {
        gtk_window_close(GTK_WINDOW(window_));
        window_ = nullptr;
    }
}

} // namespace snip
