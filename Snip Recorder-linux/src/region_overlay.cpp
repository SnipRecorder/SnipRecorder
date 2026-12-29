#include "region_overlay.hpp"

#include "ui.hpp"

#include <gio/gunixfdlist.h>
#include <gst/gst.h>
#include <gtk/gtk.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#ifdef SNIP_HAS_X11
#include <gdk/x11/gdkx.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif

namespace fs = std::filesystem;

namespace snip {

namespace {

// ---------- Custom GPU-accelerated Selection Canvas (no Cairo!) ----------

struct _SnipSelCanvas {
    GtkWidget parent_instance;
    GdkTexture* texture;
    bool has_sel;
    double sx, sy, sw, sh;
};

G_DECLARE_FINAL_TYPE(SnipSelCanvas, snip_sel_canvas, SNIP, SEL_CANVAS, GtkWidget)
G_DEFINE_TYPE(SnipSelCanvas, snip_sel_canvas, GTK_TYPE_WIDGET)

static void stroke_rect(GtkSnapshot* snapshot, float x, float y, float w, float h,
                        float thick, const GdkRGBA& color) {
    graphene_rect_t r;
    graphene_rect_init(&r, x, y, w, thick);
    gtk_snapshot_append_color(snapshot, &color, &r);
    graphene_rect_init(&r, x, y + h - thick, w, thick);
    gtk_snapshot_append_color(snapshot, &color, &r);
    graphene_rect_init(&r, x, y, thick, h);
    gtk_snapshot_append_color(snapshot, &color, &r);
    graphene_rect_init(&r, x + w - thick, y, thick, h);
    gtk_snapshot_append_color(snapshot, &color, &r);
}

static void snip_sel_canvas_snapshot(GtkWidget* widget, GtkSnapshot* snapshot) {
    auto* self = SNIP_SEL_CANVAS(widget);
    float w = static_cast<float>(gtk_widget_get_width(widget));
    float h = static_cast<float>(gtk_widget_get_height(widget));
    if (w <= 0.0f || h <= 0.0f) return;

    graphene_rect_t full;
    graphene_rect_init(&full, 0.0f, 0.0f, w, h);

    if (self->texture) {
        gtk_snapshot_append_texture(snapshot, self->texture, &full);
    }

    auto dim = parse_rgba("#000000", self->texture ? 0.45f : 0.22f);
    if (!self->has_sel) {
        gtk_snapshot_append_color(snapshot, &dim, &full);
        return;
    }

    float x0 = std::clamp(static_cast<float>(self->sx), 0.0f, w);
    float y0 = std::clamp(static_cast<float>(self->sy), 0.0f, h);
    float x1 = std::clamp(static_cast<float>(self->sx + self->sw), x0, w);
    float y1 = std::clamp(static_cast<float>(self->sy + self->sh), y0, h);
    float sw = x1 - x0;
    float sh = y1 - y0;

    graphene_rect_t r;
    if (y0 > 0.0f) {
        graphene_rect_init(&r, 0.0f, 0.0f, w, y0);
        gtk_snapshot_append_color(snapshot, &dim, &r);
    }
    if (y1 < h) {
        graphene_rect_init(&r, 0.0f, y1, w, h - y1);
        gtk_snapshot_append_color(snapshot, &dim, &r);
    }
    if (x0 > 0.0f && sh > 0.0f) {
        graphene_rect_init(&r, 0.0f, y0, x0, sh);
        gtk_snapshot_append_color(snapshot, &dim, &r);
    }
    if (x1 < w && sh > 0.0f) {
        graphene_rect_init(&r, x1, y0, w - x1, sh);
        gtk_snapshot_append_color(snapshot, &dim, &r);
    }

    auto white = parse_rgba("#FFFFFF", 1.0f);
    auto accent = parse_rgba(palette().accent, 1.0f);
    stroke_rect(snapshot, x0 - 4.0f, y0 - 4.0f, sw + 8.0f, sh + 8.0f, 1.0f, white);
    stroke_rect(snapshot, x0 - 3.0f, y0 - 3.0f, sw + 6.0f, sh + 6.0f, 3.0f, accent);
}

static void snip_sel_canvas_dispose(GObject* obj) {
    auto* self = SNIP_SEL_CANVAS(obj);
    g_clear_object(&self->texture);
    G_OBJECT_CLASS(snip_sel_canvas_parent_class)->dispose(obj);
}

static void snip_sel_canvas_class_init(SnipSelCanvasClass* klass) {
    GTK_WIDGET_CLASS(klass)->snapshot = snip_sel_canvas_snapshot;
    G_OBJECT_CLASS(klass)->dispose = snip_sel_canvas_dispose;
}

static void snip_sel_canvas_init(SnipSelCanvas* self) {
    self->texture = nullptr;
    self->has_sel = false;
    gtk_widget_set_hexpand(GTK_WIDGET(self), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(self), TRUE);
    gtk_widget_set_cursor_from_name(GTK_WIDGET(self), "crosshair");
}

// ---------- Screen Capture (X11 ximagesrc + Wayland portal) ----------

bool capture_x11_to_png(const std::string& dest) {
    GstElementFactory* f = gst_element_factory_find("ximagesrc");
    if (!f) return false;
    gst_object_unref(f);

    std::string desc = "ximagesrc num-buffers=1 show-pointer=false ! videoconvert ! pngenc ! filesink location=\"" + dest + "\"";
    GError* err = nullptr;
    GstElement* pipe = gst_parse_launch(desc.c_str(), &err);
    if (!pipe) {
        if (err) g_error_free(err);
        return false;
    }
    gst_element_set_state(pipe, GST_STATE_PLAYING);
    GstBus* bus = gst_element_get_bus(pipe);
    GstMessage* msg = gst_bus_timed_pop_filtered(
        bus, 3 * GST_SECOND, static_cast<GstMessageType>(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
    bool ok = (msg != nullptr && GST_MESSAGE_TYPE(msg) == GST_MESSAGE_EOS && fs::exists(dest));
    if (msg) gst_message_unref(msg);
    gst_object_unref(bus);
    gst_element_set_state(pipe, GST_STATE_NULL);
    gst_object_unref(pipe);
    return ok;
}

struct PortalShotCtx {
    GDBusConnection* bus = nullptr;
    guint sub_id = 0;
    guint timeout_id = 0;
    bool done = false;
    std::string fallback_path;
    std::function<void(std::string)> cb;
};

void finish_portal_shot(PortalShotCtx* ctx, const std::string& path) {
    if (ctx->done) return;
    ctx->done = true;
    if (ctx->sub_id && ctx->bus) {
        g_dbus_connection_signal_unsubscribe(ctx->bus, ctx->sub_id);
        ctx->sub_id = 0;
    }
    if (ctx->timeout_id) {
        g_source_remove(ctx->timeout_id);
        ctx->timeout_id = 0;
    }
    if (ctx->bus) {
        g_object_unref(ctx->bus);
        ctx->bus = nullptr;
    }
    auto cb = std::move(ctx->cb);
    delete ctx;
    if (cb) cb(path);
}

void on_portal_shot_response(GDBusConnection*, const gchar*, const gchar*, const gchar*,
                             const gchar*, GVariant* params, gpointer data) {
    auto* ctx = static_cast<PortalShotCtx*>(data);
    guint32 code = 1;
    GVariant* results = nullptr;
    g_variant_get(params, "(u@a{sv})", &code, &results);
    std::string found;
    if (code == 0 && results) {
        const gchar* uri = nullptr;
        if (g_variant_lookup(results, "uri", "&s", &uri) && uri) {
            gchar* local = g_filename_from_uri(uri, nullptr, nullptr);
            if (local) {
                if (fs::exists(local)) found = local;
                g_free(local);
            }
        }
    }
    if (results) g_variant_unref(results);
    if (found.empty()) {
        std::fprintf(stderr, "[SnipRecorder] Screenshot portal returned code=%u uri=%s\n", code, found.c_str());
    }
    if (found.empty() && !is_wayland() && capture_x11_to_png(ctx->fallback_path)) {
        found = ctx->fallback_path;
    }
    finish_portal_shot(ctx, found);
}

gboolean on_portal_shot_timeout(gpointer data) {
    auto* ctx = static_cast<PortalShotCtx*>(data);
    ctx->timeout_id = 0;
    std::string found;
    if (!is_wayland() && capture_x11_to_png(ctx->fallback_path)) found = ctx->fallback_path;
    finish_portal_shot(ctx, found);
    return G_SOURCE_REMOVE;
}

void capture_screen_async(std::function<void(std::string)> cb) {
    std::string tmp = (fs::temp_directory_path() / ("snip_bg_" + std::to_string(g_get_monotonic_time()) + ".png")).string();
    if (!is_wayland() && capture_x11_to_png(tmp)) {
        cb(tmp);
        return;
    }

    auto* ctx = new PortalShotCtx();
    ctx->fallback_path = tmp;
    ctx->cb = std::move(cb);
    ctx->bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!ctx->bus) {
        finish_portal_shot(ctx, (!is_wayland() && capture_x11_to_png(tmp)) ? tmp : "");
        return;
    }

    std::string token = "snip_" + std::to_string(getpid()) + "_" + std::to_string(g_get_monotonic_time());
    std::string sender = g_dbus_connection_get_unique_name(ctx->bus);
    if (!sender.empty() && sender[0] == ':') sender.erase(sender.begin());
    std::replace(sender.begin(), sender.end(), '.', '_');
    std::string req_path = "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;

    ctx->sub_id = g_dbus_connection_signal_subscribe(
        ctx->bus,
        "org.freedesktop.portal.Desktop",
        "org.freedesktop.portal.Request",
        "Response",
        req_path.c_str(),
        nullptr,
        G_DBUS_SIGNAL_FLAGS_NONE,
        on_portal_shot_response,
        ctx,
        nullptr);

    GVariantBuilder opts;
    g_variant_builder_init(&opts, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&opts, "{sv}", "handle_token", g_variant_new_string(token.c_str()));
    g_variant_builder_add(&opts, "{sv}", "modal", g_variant_new_boolean(FALSE));
    g_variant_builder_add(&opts, "{sv}", "interactive", g_variant_new_boolean(FALSE));

    GError* err = nullptr;
    GVariant* reply = g_dbus_connection_call_sync(
        ctx->bus,
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Screenshot",
        "Screenshot",
        g_variant_new("(sa{sv})", "", &opts),
        nullptr,
        G_DBUS_CALL_FLAGS_NONE,
        5000,
        nullptr,
        &err);
    if (reply) g_variant_unref(reply);
    if (err) {
        g_error_free(err);
        finish_portal_shot(ctx, (!is_wayland() && capture_x11_to_png(tmp)) ? tmp : "");
        return;
    }

    ctx->timeout_id = g_timeout_add_seconds(12, on_portal_shot_timeout, ctx);
}

// ---------- Overlay Window State ----------

struct OverlayCtx {
    GtkWidget* window = nullptr;
    SnipSelCanvas* canvas = nullptr;
    std::string bg_path;
    GdkPixbuf* pixbuf = nullptr;
    int img_w = 1920;
    int img_h = 1080;
    double start_x = 0.0;
    double start_y = 0.0;
    bool finished = false;
    std::function<void(std::optional<SnipResult>)> on_done;
};

void finish_overlay(OverlayCtx* ctx, std::optional<SnipResult> result) {
    if (ctx->finished) return;
    ctx->finished = true;
    auto cb = std::move(ctx->on_done);
    if (ctx->window) {
        gtk_window_close(GTK_WINDOW(ctx->window));
        ctx->window = nullptr;
    }
    if (ctx->pixbuf) {
        g_object_unref(ctx->pixbuf);
        ctx->pixbuf = nullptr;
    }
    delete ctx;
    if (cb) cb(std::move(result));
}

void capture_wayland_single_frame_png(const Rect& area, int src_w, int src_h, const std::string& out_png,
                                      std::function<void(bool)> done_cb) {
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus) { done_cb(false); return; }

    std::string sender = g_dbus_connection_get_unique_name(bus);
    if (!sender.empty() && sender[0] == ':') sender.erase(sender.begin());
    std::replace(sender.begin(), sender.end(), '.', '_');

    auto* xdg = std::getenv("XDG_CONFIG_HOME");
    fs::path tok_file = ((xdg && *xdg) ? fs::path(xdg) : (fs::path(g_get_home_dir()) / ".config")) / "snip-recorder" / "portal_token.txt";
    std::string saved_tok;
    {
        std::ifstream f(tok_file);
        if (f) std::getline(f, saved_tok);
        while (!saved_tok.empty() && (saved_tok.back() == '\n' || saved_tok.back() == '\r' || saved_tok.back() == ' ')) saved_tok.pop_back();
    }

    auto call = [bus, sender](const char* method, GVariant* args, const std::string& tok,
                              std::function<void(guint32, GVariant*)> cb) {
        std::string req_path = "/org/freedesktop/portal/desktop/request/" + sender + "/" + tok;
        struct SD { GDBusConnection* b; guint sid; std::function<void(guint32, GVariant*)> fn; };
        auto* sd = new SD{bus, 0, std::move(cb)};
        sd->sid = g_dbus_connection_signal_subscribe(
            bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Request",
            "Response", req_path.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant* params, gpointer data) {
                auto* d = static_cast<SD*>(data);
                g_dbus_connection_signal_unsubscribe(d->b, d->sid);
                guint32 code = 1;
                GVariant* res = nullptr;
                g_variant_get(params, "(u@a{sv})", &code, &res);
                auto fn = std::move(d->fn);
                delete d;
                if (fn) fn(code, res);
                if (res) g_variant_unref(res);
            }, sd, nullptr);
        GError* err = nullptr;
        GVariant* rep = g_dbus_connection_call_sync(
            bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
            "org.freedesktop.portal.ScreenCast", method, args, nullptr, G_DBUS_CALL_FLAGS_NONE, 10000, nullptr, &err);
        if (rep) g_variant_unref(rep);
        if (err) {
            g_dbus_connection_signal_unsubscribe(bus, sd->sid);
            auto fn = std::move(sd->fn);
            delete sd;
            g_error_free(err);
            if (fn) fn(1, nullptr);
        }
    };

    std::string base = "snip_shot_" + std::to_string(getpid()) + "_" + std::to_string(g_get_monotonic_time());
    GVariantBuilder b1;
    g_variant_builder_init(&b1, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&b1, "{sv}", "handle_token", g_variant_new_string((base + "_1").c_str()));
    g_variant_builder_add(&b1, "{sv}", "session_handle_token", g_variant_new_string((base + "_s").c_str()));

    call("CreateSession", g_variant_new("(a{sv})", &b1), base + "_1",
        [bus, call, base, saved_tok, tok_file, area, src_w, src_h, out_png, done_cb](guint32 c1, GVariant* r1) {
            if (c1 != 0 || !r1) { g_object_unref(bus); done_cb(false); return; }
            const gchar* sh = nullptr;
            if (!g_variant_lookup(r1, "session_handle", "&s", &sh) || !sh) { g_object_unref(bus); done_cb(false); return; }
            std::string sess(sh);

            GVariantBuilder b2;
            g_variant_builder_init(&b2, G_VARIANT_TYPE_VARDICT);
            g_variant_builder_add(&b2, "{sv}", "handle_token", g_variant_new_string((base + "_2").c_str()));
            g_variant_builder_add(&b2, "{sv}", "types", g_variant_new_uint32(1));
            g_variant_builder_add(&b2, "{sv}", "cursor_mode", g_variant_new_uint32(1));
            g_variant_builder_add(&b2, "{sv}", "persist_mode", g_variant_new_uint32(2));
            if (!saved_tok.empty()) g_variant_builder_add(&b2, "{sv}", "restore_token", g_variant_new_string(saved_tok.c_str()));

            call("SelectSources", g_variant_new("(oa{sv})", sess.c_str(), &b2), base + "_2",
                [bus, call, sess, base, tok_file, area, src_w, src_h, out_png, done_cb](guint32 c2, GVariant*) {
                    if (c2 != 0) { g_object_unref(bus); done_cb(false); return; }
                    GVariantBuilder b3;
                    g_variant_builder_init(&b3, G_VARIANT_TYPE_VARDICT);
                    g_variant_builder_add(&b3, "{sv}", "handle_token", g_variant_new_string((base + "_3").c_str()));

                    call("Start", g_variant_new("(osa{sv})", sess.c_str(), "", &b3), base + "_3",
                        [bus, sess, tok_file, area, src_w, src_h, out_png, done_cb](guint32 c3, GVariant* r3) {
                            bool ok = false;
                            if (c3 == 0 && r3) {
                                const gchar* nt = nullptr;
                                if (g_variant_lookup(r3, "restore_token", "&s", &nt) && nt && *nt) {
                                    try {
                                        fs::create_directories(tok_file.parent_path());
                                        std::ofstream f(tok_file);
                                        if (f) f << nt;
                                    } catch (...) {}
                                }
                                GVariant* streams = g_variant_lookup_value(r3, "streams", G_VARIANT_TYPE("a(ua{sv})"));
                                if (streams && g_variant_n_children(streams) > 0) {
                                    guint32 nid = 0;
                                    GVariant* props = nullptr;
                                    g_variant_get_child(streams, 0, "(u@a{sv})", &nid, &props);
                                    int sw = src_w, sh2 = src_h;
                                    if (props) {
                                        gint32 pw = 0, ph = 0;
                                        if (g_variant_lookup(props, "size", "(ii)", &pw, &ph) && pw > 0 && ph > 0) { sw = pw; sh2 = ph; }
                                        g_variant_unref(props);
                                    }
                                    GVariantBuilder opts;
                                    g_variant_builder_init(&opts, G_VARIANT_TYPE_VARDICT);
                                    GUnixFDList* fdl = nullptr;
                                    GVariant* rep = g_dbus_connection_call_with_unix_fd_list_sync(
                                        bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                        "org.freedesktop.portal.ScreenCast", "OpenPipeWireRemote",
                                        g_variant_new("(oa{sv})", sess.c_str(), &opts), G_VARIANT_TYPE("(h)"),
                                        G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &fdl, nullptr, nullptr);
                                    int fd = -1;
                                    if (rep && fdl) {
                                        gint32 idx = 0;
                                        g_variant_get(rep, "(h)", &idx);
                                        fd = g_unix_fd_list_get(fdl, idx, nullptr);
                                    }
                                    if (fdl) g_object_unref(fdl);
                                    if (rep) g_variant_unref(rep);

                                    double sx = (src_w > 0) ? (static_cast<double>(sw) / src_w) : 1.0;
                                    double sy = (src_h > 0) ? (static_cast<double>(sh2) / src_h) : 1.0;
                                    int cx = std::clamp(static_cast<int>(area.x * sx), 0, std::max(0, sw - 2));
                                    int cy = std::clamp(static_cast<int>(area.y * sy), 0, std::max(0, sh2 - 2));
                                    int cw = std::clamp(static_cast<int>(area.w * sx), 2, sw - cx);
                                    int ch = std::clamp(static_cast<int>(area.h * sy), 2, sh2 - cy);
                                    int right = std::max(0, sw - (cx + cw));
                                    int bottom = std::max(0, sh2 - (cy + ch));

                                    std::string fd_arg = (fd >= 0) ? (" fd=" + std::to_string(fd)) : "";
                                    std::string desc = "pipewiresrc path=" + std::to_string(nid) + fd_arg +
                                        " num-buffers=1 do-timestamp=true ! video/x-raw ! videoconvert ! "
                                        "videocrop left=" + std::to_string(cx) + " right=" + std::to_string(right) +
                                        " top=" + std::to_string(cy) + " bottom=" + std::to_string(bottom) +
                                        " ! videoconvert ! pngenc ! filesink location=\"" + out_png + "\"";
                                    if (GstElement* pipe = gst_parse_launch(desc.c_str(), nullptr)) {
                                        gst_element_set_state(pipe, GST_STATE_PLAYING);
                                        GstBus* gbus = gst_element_get_bus(pipe);
                                        GstMessage* msg = gst_bus_timed_pop_filtered(
                                            gbus, 4 * GST_SECOND, static_cast<GstMessageType>(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
                                        ok = (msg && GST_MESSAGE_TYPE(msg) == GST_MESSAGE_EOS && fs::exists(out_png));
                                        if (msg) gst_message_unref(msg);
                                        gst_object_unref(gbus);
                                        gst_element_set_state(pipe, GST_STATE_NULL);
                                        gst_object_unref(pipe);
                                    }
                                    if (fd >= 0) ::close(fd);
                                }
                                if (streams) g_variant_unref(streams);
                            }
                            if (GVariant* cl = g_dbus_connection_call_sync(
                                    bus, "org.freedesktop.portal.Desktop", sess.c_str(),
                                    "org.freedesktop.portal.Session", "Close",
                                    nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr)) {
                                g_variant_unref(cl);
                            }
                            g_object_unref(bus);
                            done_cb(ok);
                        });
                });
        });
}

void crop_and_finish(OverlayCtx* ctx, int px, int py, int pw, int ph, bool all_screens) {
    if (settings().video) {
        pw = std::max(2, pw & ~1);
        ph = std::max(2, ph & ~1);
    }
    px = std::clamp(px, 0, std::max(0, ctx->img_w - 2));
    py = std::clamp(py, 0, std::max(0, ctx->img_h - 2));
    pw = std::clamp(pw, 2, ctx->img_w - px);
    ph = std::clamp(ph, 2, ctx->img_h - py);

    std::string out = (fs::temp_directory_path() / ("snip_" + std::to_string(g_get_monotonic_time()) + ".png")).string();
    if (ctx->pixbuf) {
        GdkPixbuf* sub = gdk_pixbuf_new_subpixbuf(ctx->pixbuf, px, py, pw, ph);
        if (sub) {
            gdk_pixbuf_save(sub, out.c_str(), "png", nullptr, nullptr);
            g_object_unref(sub);
        }
        SnipResult res;
        res.area = {px, py, pw, ph};
        res.source_w = ctx->img_w;
        res.source_h = ctx->img_h;
        res.all_screens = all_screens;
        res.image_path = out;
        finish_overlay(ctx, std::move(res));
        return;
    }

    // Video mode without frozen pixbuf doesn't need a PNG screenshot
    if (settings().video) {
        SnipResult res;
        res.area = {px, py, pw, ph};
        res.source_w = ctx->img_w;
        res.source_h = ctx->img_h;
        res.all_screens = all_screens;
        finish_overlay(ctx, std::move(res));
        return;
    }

    // Screenshot mode on Wayland when portal Screenshot refused silent capture:
    // Close overlay first so it isn't in the shot, then grab 1 frame via ScreenCast!
    int src_w = ctx->img_w;
    int src_h = ctx->img_h;
    auto cb = std::move(ctx->on_done);
    ctx->finished = true;
    if (ctx->window) {
        gtk_window_close(GTK_WINDOW(ctx->window));
        ctx->window = nullptr;
    }
    delete ctx;

    struct ShotJob {
        Rect area;
        int sw, sh;
        std::string out;
        std::function<void(std::optional<SnipResult>)> cb;
    };
    auto* job = new ShotJob{Rect{px, py, pw, ph}, src_w, src_h, out, std::move(cb)};
    g_timeout_add(120, [](gpointer data) -> gboolean {
        auto* j = static_cast<ShotJob*>(data);
        capture_wayland_single_frame_png(j->area, j->sw, j->sh, j->out, [j](bool ok) {
            if (ok) {
                SnipResult res;
                res.area = j->area;
                res.source_w = j->sw;
                res.source_h = j->sh;
                res.image_path = j->out;
                if (j->cb) j->cb(std::move(res));
            } else {
                if (j->cb) j->cb(std::nullopt);
            }
            delete j;
        });
        return G_SOURCE_REMOVE;
    }, job);
}

void open_overlay(const std::string& bg_path, std::function<void(std::optional<SnipResult>)> on_done) {
    auto mons = all_monitors();
    auto* ctx = new OverlayCtx();
    ctx->bg_path = bg_path;
    ctx->on_done = std::move(on_done);
    ctx->img_w = mons[0].bounds.w * mons[0].scale;
    ctx->img_h = mons[0].bounds.h * mons[0].scale;

    GdkTexture* texture = nullptr;
    if (!bg_path.empty() && fs::exists(bg_path)) {
        GError* err = nullptr;
        ctx->pixbuf = gdk_pixbuf_new_from_file(bg_path.c_str(), &err);
        if (ctx->pixbuf) {
            ctx->img_w = gdk_pixbuf_get_width(ctx->pixbuf);
            ctx->img_h = gdk_pixbuf_get_height(ctx->pixbuf);
            texture = gdk_texture_new_for_pixbuf(ctx->pixbuf);
        }
        if (err) g_error_free(err);
    }

    ctx->window = gtk_window_new();
    gtk_widget_add_css_class(ctx->window, "snip-overlay");
    gtk_window_set_decorated(GTK_WINDOW(ctx->window), FALSE);
    gtk_window_set_title(GTK_WINDOW(ctx->window), "Snip Recorder Overlay");
    Rect desk = desktop_bounds();
    int mon_scale = std::max(1, mons[0].scale);
    if (is_wayland()) {
        if (texture) {
            gtk_window_fullscreen(GTK_WINDOW(ctx->window));
        } else {
            // Without a captured screenshot, use maximize() instead of fullscreen()
            // so GNOME Mutter does NOT draw an opaque black backdrop behind the overlay.
            gtk_window_maximize(GTK_WINDOW(ctx->window));
        }
    } else {
        int win_w = std::max(1, ctx->img_w / mon_scale);
        int win_h = std::max(1, ctx->img_h / mon_scale);
        gtk_window_set_default_size(GTK_WINDOW(ctx->window), win_w, win_h);
#ifdef SNIP_HAS_X11
        g_signal_connect(ctx->window, "realize", G_CALLBACK(+[](GtkWidget* w, gpointer data) {
            auto* c = static_cast<OverlayCtx*>(data);
            GdkSurface* surf = gtk_native_get_surface(GTK_NATIVE(w));
            if (!surf || !GDK_IS_X11_SURFACE(surf)) return;
            GdkDisplay* disp = gdk_surface_get_display(surf);
            if (!GDK_IS_X11_DISPLAY(disp)) return;
            Display* xdisp = gdk_x11_display_get_xdisplay(disp);
            Window xid = gdk_x11_surface_get_xid(surf);
            Atom wm_state = XInternAtom(xdisp, "_NET_WM_STATE", False);
            Atom atoms[3];
            atoms[0] = XInternAtom(xdisp, "_NET_WM_STATE_ABOVE", False);
            atoms[1] = XInternAtom(xdisp, "_NET_WM_STATE_SKIP_TASKBAR", False);
            atoms[2] = XInternAtom(xdisp, "_NET_WM_STATE_SKIP_PAGER", False);
            XChangeProperty(xdisp, xid, wm_state, XA_ATOM, 32, PropModeReplace,
                            reinterpret_cast<unsigned char*>(atoms), 3);
            XSizeHints hints{};
            hints.flags = USPosition | PPosition | USSize | PSize;
            hints.x = 0;
            hints.y = 0;
            hints.width = c->img_w;
            hints.height = c->img_h;
            XSetWMNormalHints(xdisp, xid, &hints);
            XMoveResizeWindow(xdisp, xid, 0, 0, static_cast<unsigned int>(c->img_w),
                              static_cast<unsigned int>(c->img_h));
        }), ctx);
        g_signal_connect(ctx->window, "map", G_CALLBACK(+[](GtkWidget* w, gpointer data) {
            auto* c = static_cast<OverlayCtx*>(data);
            GdkSurface* surf = gtk_native_get_surface(GTK_NATIVE(w));
            if (!surf || !GDK_IS_X11_SURFACE(surf)) return;
            GdkDisplay* disp = gdk_surface_get_display(surf);
            if (!GDK_IS_X11_DISPLAY(disp)) return;
            Display* xdisp = gdk_x11_display_get_xdisplay(disp);
            Window xid = gdk_x11_surface_get_xid(surf);
            XMoveResizeWindow(xdisp, xid, 0, 0, static_cast<unsigned int>(c->img_w),
                              static_cast<unsigned int>(c->img_h));
            XRaiseWindow(xdisp, xid);
            XFlush(xdisp);
        }), ctx);
#endif
    }

    GtkWidget* overlay = gtk_overlay_new();
    gtk_window_set_child(GTK_WINDOW(ctx->window), overlay);

    ctx->canvas = SNIP_SEL_CANVAS(g_object_new(snip_sel_canvas_get_type(), nullptr));
    ctx->canvas->texture = texture;
    gtk_overlay_set_child(GTK_OVERLAY(overlay), GTK_WIDGET(ctx->canvas));

    // Floating option bar at top center
    GtkWidget* fps_choice = make_choice({"30 fps", "60 fps"}, settings().fps == 60 ? 1 : 0, [](int i) {
        settings().fps = (i == 1) ? 60 : 30;
    });
    GtkWidget* qual_choice = make_choice({"Standard", "High", "Ultra"}, settings().quality, [](int i) {
        settings().quality = i;
    });
    GtkWidget* video_row = make_row(8);
    gtk_box_append(GTK_BOX(video_row), fps_choice);
    gtk_box_append(GTK_BOX(video_row), qual_choice);
    gtk_widget_set_visible(video_row, settings().video ? TRUE : FALSE);

    GtkWidget* mode_choice = make_choice({"Screenshot", "Video"}, settings().video ? 1 : 0, [video_row](int i) {
        settings().video = (i == 1);
        gtk_widget_set_visible(video_row, settings().video ? TRUE : FALSE);
    });

    GtkWidget* bar_items = make_row(8);
    gtk_box_append(GTK_BOX(bar_items), mode_choice);
    gtk_box_append(GTK_BOX(bar_items), video_row);
    gtk_box_append(GTK_BOX(bar_items), make_pill("Full screen", [ctx, mons, desk, mon_scale]() {
        if (!is_wayland() && mons.size() > 1) {
            int fx = std::max(0, (mons[0].bounds.x - desk.x) * mon_scale);
            int fy = std::max(0, (mons[0].bounds.y - desk.y) * mon_scale);
            int fw = std::min(ctx->img_w - fx, mons[0].bounds.w * mon_scale);
            int fh = std::min(ctx->img_h - fy, mons[0].bounds.h * mon_scale);
            crop_and_finish(ctx, fx, fy, fw, fh, false);
        } else {
            crop_and_finish(ctx, 0, 0, ctx->img_w, ctx->img_h, false);
        }
    }));
    if (mons.size() > 1) {
        gtk_box_append(GTK_BOX(bar_items), make_pill("All screens", [ctx]() {
            crop_and_finish(ctx, 0, 0, ctx->img_w, ctx->img_h, true);
        }));
    }
    gtk_box_append(GTK_BOX(bar_items), make_pill("✕", [ctx]() { finish_overlay(ctx, std::nullopt); }));

    GtkWidget* bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(bar, "floating-bar");
    gtk_widget_set_halign(bar, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(bar, GTK_ALIGN_START);
    gtk_widget_set_margin_top(bar, 24);
    if (!is_wayland() && mons.size() > 1) {
        gtk_widget_set_margin_start(bar, std::max(0, mons[0].bounds.x - desk.x));
        gtk_widget_set_margin_end(bar, std::max(0, (desk.x + desk.w) - (mons[0].bounds.x + mons[0].bounds.w)));
    }
    gtk_box_append(GTK_BOX(bar), bar_items);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), bar);

    // Drag gesture on canvas
    GtkGesture* drag = gtk_gesture_drag_new();
    g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkGestureDrag*, double x, double y, gpointer data) {
        auto* c = static_cast<OverlayCtx*>(data);
        c->start_x = x;
        c->start_y = y;
        c->canvas->has_sel = true;
        c->canvas->sx = x;
        c->canvas->sy = y;
        c->canvas->sw = 0.0;
        c->canvas->sh = 0.0;
        gtk_widget_queue_draw(GTK_WIDGET(c->canvas));
    }), ctx);
    g_signal_connect(drag, "drag-update", G_CALLBACK(+[](GtkGestureDrag*, double dx, double dy, gpointer data) {
        auto* c = static_cast<OverlayCtx*>(data);
        double x0 = c->start_x;
        double y0 = c->start_y;
        double x1 = x0 + dx;
        double y1 = y0 + dy;
        c->canvas->has_sel = true;
        c->canvas->sx = std::min(x0, x1);
        c->canvas->sy = std::min(y0, y1);
        c->canvas->sw = std::abs(dx);
        c->canvas->sh = std::abs(dy);
        gtk_widget_queue_draw(GTK_WIDGET(c->canvas));
    }), ctx);
    g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkGestureDrag*, double dx, double dy, gpointer data) {
        auto* c = static_cast<OverlayCtx*>(data);
        double cw = std::max(1, gtk_widget_get_width(GTK_WIDGET(c->canvas)));
        double ch = std::max(1, gtk_widget_get_height(GTK_WIDGET(c->canvas)));
        double rx = std::min(c->start_x, c->start_x + dx);
        double ry = std::min(c->start_y, c->start_y + dy);
        double rw = std::abs(dx);
        double rh = std::abs(dy);
        double sx = static_cast<double>(c->img_w) / cw;
        double sy = static_cast<double>(c->img_h) / ch;
        int px = std::max(0, static_cast<int>(std::lround(rx * sx)));
        int py = std::max(0, static_cast<int>(std::lround(ry * sy)));
        int pw = std::min(c->img_w - px, static_cast<int>(std::lround(rw * sx)));
        int ph = std::min(c->img_h - py, static_cast<int>(std::lround(rh * sy)));
        if (pw >= 64 && ph >= 64) {
            crop_and_finish(c, px, py, pw, ph, false);
        } else {
            c->canvas->has_sel = false;
            gtk_widget_queue_draw(GTK_WIDGET(c->canvas));
        }
    }), ctx);
    gtk_widget_add_controller(GTK_WIDGET(ctx->canvas), GTK_EVENT_CONTROLLER(drag));

    // Esc to cancel
    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType, gpointer data) -> gboolean {
        if (keyval == GDK_KEY_Escape) {
            finish_overlay(static_cast<OverlayCtx*>(data), std::nullopt);
            return TRUE;
        }
        return FALSE;
    }), ctx);
    gtk_widget_add_controller(ctx->window, keys);

    g_signal_connect(ctx->window, "close-request", G_CALLBACK(+[](GtkWindow*, gpointer data) -> gboolean {
        auto* c = static_cast<OverlayCtx*>(data);
        if (!c->finished) {
            c->finished = true;
            auto cb = std::move(c->on_done);
            if (c->pixbuf) { g_object_unref(c->pixbuf); c->pixbuf = nullptr; }
            c->window = nullptr;
            delete c;
            if (cb) cb(std::nullopt);
        }
        return FALSE;
    }), ctx);

    gtk_window_present(GTK_WINDOW(ctx->window));
}

} // namespace

void select_region_async(std::function<void(std::optional<SnipResult>)> callback) {
    capture_screen_async([cb = std::move(callback)](std::string bg_path) mutable {
        open_overlay(bg_path, std::move(cb));
    });
}

} // namespace snip
