#include "recorder.hpp"

#include <gio/gunixfdlist.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace snip {

namespace {

bool has_element(const char* name) {
    GstElementFactory* f = gst_element_factory_find(name);
    if (!f) return false;
    gst_object_unref(f);
    return true;
}

fs::path restore_token_path() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    fs::path base = (xdg && *xdg) ? fs::path(xdg) : (fs::path(g_get_home_dir()) / ".config");
    return base / "snip-recorder" / "portal_token.txt";
}

std::string load_restore_token() {
    std::ifstream f(restore_token_path());
    std::string tok;
    if (f) std::getline(f, tok);
    while (!tok.empty() && (tok.back() == '\n' || tok.back() == '\r' || tok.back() == ' ')) tok.pop_back();
    return tok;
}

void save_restore_token(const std::string& tok) {
    if (tok.empty()) return;
    try {
        auto p = restore_token_path();
        fs::create_directories(p.parent_path());
        std::ofstream f(p);
        if (f) f << tok;
    } catch (...) {}
}

std::string video_enc_str(const CodecProfile& p, int bitrate_bps) {
    int kbps = std::max(500, bitrate_bps / 1000);
    std::string parse = has_element("h264parse") ? " ! h264parse" : "";
    if (p.video_enc == "x264enc") {
        return "x264enc bitrate=" + std::to_string(kbps) +
               " speed-preset=veryfast tune=zerolatency key-int-max=60" + parse;
    }
    if (p.video_enc == "openh264enc") {
        return "openh264enc bitrate=" + std::to_string(bitrate_bps) + parse;
    }
    if (p.video_enc == "vaapih264enc" || p.video_enc == "nvh264enc") {
        return p.video_enc + " bitrate=" + std::to_string(kbps) + parse;
    }
    if (p.video_enc == "vp8enc" || p.video_enc == "vp9enc") {
        return p.video_enc + " target-bitrate=" + std::to_string(bitrate_bps) + " deadline=1 cpu-used=6 threads=4";
    }
    return p.video_enc;
}

std::string audio_enc_str(const CodecProfile& p) {
    if (p.audio_enc == "avenc_aac" || p.audio_enc == "faac" || p.audio_enc == "voaacenc") {
        return p.audio_enc + " bitrate=192000";
    }
    if (p.audio_enc == "opusenc") return "opusenc bitrate=128000";
    if (p.audio_enc == "vorbisenc") return "vorbisenc";
    return "";
}

std::string timestamp_str() {
    std::time_t now = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", std::localtime(&now));
    return buf;
}

} // namespace

CodecProfile detect_codec_profile() {
    const char* h264_list[] = {"x264enc", "openh264enc", "vaapih264enc", "nvh264enc"};
    const char* aac_list[] = {"avenc_aac", "faac", "voaacenc"};
    std::string h264, aac;
    for (const char* e : h264_list) {
        if (has_element(e)) { h264 = e; break; }
    }
    for (const char* e : aac_list) {
        if (has_element(e)) { aac = e; break; }
    }
    if (!h264.empty() && has_element("mp4mux")) {
        return {h264, aac, "mp4mux", ".mp4", true};
    }

    const char* webm_v_list[] = {"vp8enc", "vp9enc"};
    const char* webm_a_list[] = {"opusenc", "vorbisenc"};
    std::string wv, wa;
    for (const char* e : webm_v_list) {
        if (has_element(e)) { wv = e; break; }
    }
    for (const char* e : webm_a_list) {
        if (has_element(e)) { wa = e; break; }
    }
    if (!wv.empty() && has_element("webmmux")) {
        return {wv, wa, "webmmux", ".webm", false};
    }
    throw std::runtime_error(
        "No supported GStreamer video encoder found. Install gstreamer1.0-plugins-ugly/libav (H.264) or good (VP8).");
}

double probe_duration(const std::string& path) {
    std::string desc = "filesrc location=\"" + path + "\" ! decodebin ! fakesink";
    GstElement* pipe = gst_parse_launch(desc.c_str(), nullptr);
    if (!pipe) return 0.0;
    gst_element_set_state(pipe, GST_STATE_PAUSED);
    gst_element_get_state(pipe, nullptr, nullptr, 3 * GST_SECOND);
    gint64 dur = 0;
    double secs = 0.0;
    if (gst_element_query_duration(pipe, GST_FORMAT_TIME, &dur) && dur > 0) {
        secs = static_cast<double>(dur) / static_cast<double>(GST_SECOND);
    }
    gst_element_set_state(pipe, GST_STATE_NULL);
    gst_object_unref(pipe);
    return secs;
}

void export_video(const std::string& source, const std::string& dest,
                  double start_s, double end_s, double duration_s, bool mute) {
    bool no_trim = (start_s < 0.1 && (duration_s - end_s) < 0.1);
    if (!mute && no_trim) {
        fs::copy_file(source, dest, fs::copy_options::overwrite_existing);
        return;
    }

    auto profile = detect_codec_profile();
    std::string v_enc = video_enc_str(profile, 10'000'000);
    std::string a_enc = (!mute && !profile.audio_enc.empty()) ? audio_enc_str(profile) : "";
    std::ostringstream oss;
    if (!a_enc.empty()) {
        oss << "filesrc location=\"" << source << "\" ! decodebin name=d "
            << "d. ! queue ! videoconvert ! " << v_enc << " ! queue ! " << profile.muxer
            << " name=m ! filesink location=\"" << dest << "\" "
            << "d. ! queue ! audioconvert ! audioresample ! " << a_enc << " ! queue ! m.";
    } else {
        oss << "filesrc location=\"" << source << "\" ! decodebin ! queue ! videoconvert ! "
            << v_enc << " ! " << profile.muxer << " ! filesink location=\"" << dest << "\"";
    }
    GError* err = nullptr;
    GstElement* pipe = gst_parse_launch(oss.str().c_str(), &err);
    if (!pipe) {
        std::string msg = err ? err->message : "Failed to create export pipeline";
        if (err) g_error_free(err);
        throw std::runtime_error(msg);
    }
    gst_element_set_state(pipe, GST_STATE_PAUSED);
    gst_element_get_state(pipe, nullptr, nullptr, 5 * GST_SECOND);
    gst_element_seek(pipe, 1.0, GST_FORMAT_TIME,
                     static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE),
                     GST_SEEK_TYPE_SET, static_cast<gint64>(std::max(0.0, start_s) * GST_SECOND),
                     GST_SEEK_TYPE_SET, static_cast<gint64>(std::max(start_s + 0.2, end_s) * GST_SECOND));
    gst_element_set_state(pipe, GST_STATE_PLAYING);
    GstBus* bus = gst_element_get_bus(pipe);
    GstMessage* msg = gst_bus_timed_pop_filtered(
        bus, 300 * GST_SECOND, static_cast<GstMessageType>(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
    bool ok = (msg != nullptr && GST_MESSAGE_TYPE(msg) == GST_MESSAGE_EOS);
    std::string err_msg = "Export failed";
    if (msg && GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR) {
        GError* e = nullptr;
        gst_message_parse_error(msg, &e, nullptr);
        if (e) { err_msg = e->message; g_error_free(e); }
    }
    if (msg) gst_message_unref(msg);
    gst_object_unref(bus);
    gst_element_set_state(pipe, GST_STATE_NULL);
    gst_object_unref(pipe);
    if (!ok) throw std::runtime_error(err_msg);
}

ScreenRecorder::~ScreenRecorder() {
    cleanup();
}

void ScreenRecorder::start(const Rect& region, int source_w, int source_h,
                           int fps, int bitrate_bps, bool show_cursor,
                           bool mic_on, const std::string& mic_device, int mic_volume,
                           bool sys_on, const std::string& sys_device, int sys_volume,
                           std::function<void()> on_started,
                           std::function<void(std::string)> on_complete,
                           std::function<void(std::string)> on_error) {
    cleanup();
    on_started_ = std::move(on_started);
    on_complete_ = std::move(on_complete);
    on_error_ = std::move(on_error);
    stopping_ = false;
    paused_ = false;

    CodecProfile profile;
    try {
        profile = detect_codec_profile();
    } catch (const std::exception& e) {
        if (on_error_) on_error_(e.what());
        return;
    }

    output_path_ = (fs::temp_directory_path() / ("snip_" + timestamp_str() + profile.ext)).string();

    if (is_wayland()) {
        start_wayland_portal(profile, region, source_w, source_h, fps, bitrate_bps, show_cursor,
                             mic_on, mic_device, mic_volume, sys_on, sys_device, sys_volume);
    } else {
        std::ostringstream src;
        src << "ximagesrc use-damage=false show-pointer=" << (show_cursor ? "true" : "false")
            << " startx=" << region.x << " starty=" << region.y
            << " endx=" << (region.x + region.w - 1) << " endy=" << (region.y + region.h - 1);
        launch_pipeline(profile, src.str(), region, source_w, source_h, false,
                        fps, bitrate_bps, mic_on, mic_device, mic_volume,
                        sys_on, sys_device, sys_volume);
    }
}

namespace {

using PortalRespFn = std::function<void(guint32, GVariant*)>;

struct SubData {
    GDBusConnection* bus = nullptr;
    guint sub_id = 0;
    PortalRespFn cb;
};

void portal_call(GDBusConnection* bus, const std::string& sender,
                 const char* method, GVariant* args, const std::string& token,
                 PortalRespFn cb) {
    std::string req_path = "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
    auto* sd = new SubData{bus, 0, std::move(cb)};
    sd->sub_id = g_dbus_connection_signal_subscribe(
        bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Request",
        "Response", req_path.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*,
           GVariant* params, gpointer data) {
            auto* d = static_cast<SubData*>(data);
            g_dbus_connection_signal_unsubscribe(d->bus, d->sub_id);
            guint32 code = 1;
            GVariant* res = nullptr;
            g_variant_get(params, "(u@a{sv})", &code, &res);
            auto fn = std::move(d->cb);
            delete d;
            if (fn) fn(code, res);
            if (res) g_variant_unref(res);
        }, sd, nullptr);

    GError* err = nullptr;
    GVariant* reply = g_dbus_connection_call_sync(
        bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.ScreenCast", method, args, nullptr,
        G_DBUS_CALL_FLAGS_NONE, 10000, nullptr, &err);
    if (reply) g_variant_unref(reply);
    if (err) {
        g_dbus_connection_signal_unsubscribe(bus, sd->sub_id);
        auto fn = std::move(sd->cb);
        delete sd;
        g_error_free(err);
        if (fn) fn(1, nullptr);
    }
}

int open_pipewire_remote_fd(GDBusConnection* bus, const std::string& session_handle) {
    GVariantBuilder opts;
    g_variant_builder_init(&opts, G_VARIANT_TYPE_VARDICT);
    GUnixFDList* fd_list = nullptr;
    GError* err = nullptr;
    GVariant* reply = g_dbus_connection_call_with_unix_fd_list_sync(
        bus,
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.ScreenCast",
        "OpenPipeWireRemote",
        g_variant_new("(oa{sv})", session_handle.c_str(), &opts),
        G_VARIANT_TYPE("(h)"),
        G_DBUS_CALL_FLAGS_NONE,
        5000,
        nullptr,
        &fd_list,
        nullptr,
        &err);
    if (err) {
        std::fprintf(stderr, "[SnipRecorder] OpenPipeWireRemote error: %s\n", err->message);
        g_error_free(err);
        return -1;
    }
    int fd = -1;
    if (reply && fd_list) {
        gint32 idx = 0;
        g_variant_get(reply, "(h)", &idx);
        GError* fd_err = nullptr;
        fd = g_unix_fd_list_get(fd_list, idx, &fd_err);
        if (fd_err) g_error_free(fd_err);
    }
    if (fd_list) g_object_unref(fd_list);
    if (reply) g_variant_unref(reply);
    return fd;
}

} // namespace

void ScreenRecorder::start_wayland_portal(const CodecProfile& profile, const Rect& region,
                                          int source_w, int source_h, int fps, int bitrate_bps,
                                          bool show_cursor,
                                          bool mic_on, const std::string& mic_device, int mic_volume,
                                          bool sys_on, const std::string& sys_device, int sys_volume) {
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus) { fail("DBus unavailable"); return; }

    std::string sender = g_dbus_connection_get_unique_name(bus);
    if (!sender.empty() && sender[0] == ':') sender.erase(sender.begin());
    std::replace(sender.begin(), sender.end(), '.', '_');

    std::string base_tok = "snip_sc_" + std::to_string(getpid()) + "_" + std::to_string(g_get_monotonic_time());
    std::string tok1 = base_tok + "_1";
    std::string tok2 = base_tok + "_2";
    std::string tok3 = base_tok + "_3";
    std::string sess_tok = "snip_sess_" + std::to_string(getpid()) + "_" + std::to_string(g_get_monotonic_time());

    GVariantBuilder b1;
    g_variant_builder_init(&b1, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&b1, "{sv}", "handle_token", g_variant_new_string(tok1.c_str()));
    g_variant_builder_add(&b1, "{sv}", "session_handle_token", g_variant_new_string(sess_tok.c_str()));

    portal_call(bus, sender, "CreateSession", g_variant_new("(a{sv})", &b1), tok1,
        [this, bus, sender, tok2, tok3, profile, region, source_w, source_h, fps, bitrate_bps, show_cursor,
         mic_on, mic_device, mic_volume, sys_on, sys_device, sys_volume](guint32 code, GVariant* res) {
            if (code != 0 || !res) {
                g_object_unref(bus);
                fail("Screen capture permission denied");
                return;
            }
            const gchar* sh = nullptr;
            if (!g_variant_lookup(res, "session_handle", "&s", &sh) || !sh) {
                g_object_unref(bus);
                fail("Portal did not return a session handle");
                return;
            }
            std::string sess(sh);
            portal_session_ = sess;

            // OBS Studio style: persist_mode=2 + restore_token so Wayland remembers permission!
            GVariantBuilder b2;
            g_variant_builder_init(&b2, G_VARIANT_TYPE_VARDICT);
            g_variant_builder_add(&b2, "{sv}", "handle_token", g_variant_new_string(tok2.c_str()));
            g_variant_builder_add(&b2, "{sv}", "types", g_variant_new_uint32(1)); // monitor
            g_variant_builder_add(&b2, "{sv}", "cursor_mode", g_variant_new_uint32(show_cursor ? 2 : 1));
            g_variant_builder_add(&b2, "{sv}", "persist_mode", g_variant_new_uint32(2));
            std::string saved_tok = load_restore_token();
            if (!saved_tok.empty()) {
                g_variant_builder_add(&b2, "{sv}", "restore_token", g_variant_new_string(saved_tok.c_str()));
            }

            portal_call(bus, sender, "SelectSources", g_variant_new("(oa{sv})", sess.c_str(), &b2), tok2,
                [this, bus, sender, sess, tok3, profile, region, source_w, source_h, fps, bitrate_bps,
                 mic_on, mic_device, mic_volume, sys_on, sys_device, sys_volume](guint32 code2, GVariant*) {
                    if (code2 != 0) {
                        g_object_unref(bus);
                        fail("Screen selection cancelled");
                        return;
                    }
                    GVariantBuilder b3;
                    g_variant_builder_init(&b3, G_VARIANT_TYPE_VARDICT);
                    g_variant_builder_add(&b3, "{sv}", "handle_token", g_variant_new_string(tok3.c_str()));

                    portal_call(bus, sender, "Start", g_variant_new("(osa{sv})", sess.c_str(), "", &b3), tok3,
                        [this, bus, sess, profile, region, source_w, source_h, fps, bitrate_bps,
                         mic_on, mic_device, mic_volume, sys_on, sys_device, sys_volume](guint32 code3, GVariant* res3) {
                            if (code3 != 0 || !res3) {
                                g_object_unref(bus);
                                fail("ScreenCast start cancelled");
                                return;
                            }
                            const gchar* new_tok = nullptr;
                            if (g_variant_lookup(res3, "restore_token", "&s", &new_tok) && new_tok && *new_tok) {
                                save_restore_token(new_tok);
                            }

                            GVariant* streams = g_variant_lookup_value(res3, "streams", G_VARIANT_TYPE("a(ua{sv})"));
                            if (!streams || g_variant_n_children(streams) == 0) {
                                if (streams) g_variant_unref(streams);
                                g_object_unref(bus);
                                fail("No screen stream returned by portal");
                                return;
                            }
                            guint32 node_id = 0;
                            GVariant* props = nullptr;
                            g_variant_get_child(streams, 0, "(u@a{sv})", &node_id, &props);
                            int stream_w = source_w;
                            int stream_h = source_h;
                            if (props) {
                                gint32 pw_w = 0;
                                gint32 pw_h = 0;
                                if (g_variant_lookup(props, "size", "(ii)", &pw_w, &pw_h) && pw_w > 0 && pw_h > 0) {
                                    stream_w = pw_w;
                                    stream_h = pw_h;
                                }
                                g_variant_unref(props);
                            }
                            g_variant_unref(streams);

                            // Scale selected region proportionally if overlay size != PipeWire stream size
                            Rect scaled_region = region;
                            if (source_w > 0 && source_h > 0 && (stream_w != source_w || stream_h != source_h)) {
                                double sx = static_cast<double>(stream_w) / static_cast<double>(source_w);
                                double sy = static_cast<double>(stream_h) / static_cast<double>(source_h);
                                scaled_region.x = static_cast<int>(region.x * sx);
                                scaled_region.y = static_cast<int>(region.y * sy);
                                scaled_region.w = std::max(2, static_cast<int>(region.w * sx) & ~1);
                                scaled_region.h = std::max(2, static_cast<int>(region.h * sy) & ~1);
                            }
                            std::fprintf(stderr, "[SnipRecorder] Stream node=%u size=%dx%d crop_from=%dx%d region=(%d,%d %dx%d)\n",
                                         node_id, stream_w, stream_h, source_w, source_h,
                                         scaled_region.x, scaled_region.y, scaled_region.w, scaled_region.h);

                            // OBS Studio style: call OpenPipeWireRemote to get authorized FD
                            pipewire_fd_ = open_pipewire_remote_fd(bus, sess);
                            g_object_unref(bus);

                            pw_node_id_ = node_id;
                            tried_gl_fallback_ = false;
                            got_first_buffer_ = false;
                            active_profile_ = profile;
                            active_region_ = scaled_region;
                            active_stream_w_ = stream_w;
                            active_stream_h_ = stream_h;
                            active_fps_ = fps;
                            active_bitrate_ = bitrate_bps;
                            active_mic_on_ = mic_on;
                            active_mic_dev_ = mic_device;
                            active_mic_vol_ = mic_volume;
                            active_sys_on_ = sys_on;
                            active_sys_dev_ = sys_device;
                            active_sys_vol_ = sys_volume;

                            // Request CPU-readable video/x-raw first so pipewiresrc doesn't negotiate
                            // DMA_DRM into videoconvert and fail with not-linked (-1).
                            std::ostringstream vsrc;
                            vsrc << "pipewiresrc name=pwsrc path=" << node_id
                                 << " client-name=SnipRecorder do-timestamp=true keepalive-time=1000";
                            if (pipewire_fd_ >= 0) {
                                vsrc << " fd=" << pipewire_fd_;
                            }
                            vsrc << " ! video/x-raw";

                            launch_pipeline(profile, vsrc.str(), scaled_region, stream_w, stream_h, true,
                                            fps, bitrate_bps, mic_on, mic_device, mic_volume,
                                            sys_on, sys_device, sys_volume);
                        });
                });
        });
}

void ScreenRecorder::launch_pipeline(const CodecProfile& profile, const std::string& video_src,
                                     const Rect& region, int source_w, int source_h, bool apply_crop,
                                     int fps, int bitrate_bps,
                                     bool mic_on, const std::string& mic_device, int mic_volume,
                                     bool sys_on, const std::string& sys_device, int sys_volume) {
    // Compute videocrop margins when cropping a full-screen PipeWire stream
    std::string crop_str;
    if (apply_crop && source_w > 0 && source_h > 0) {
        int left = std::clamp(region.x, 0, source_w - 2);
        int top = std::clamp(region.y, 0, source_h - 2);
        int right = std::clamp(source_w - (region.x + region.w), 0, source_w - left - 2);
        int bottom = std::clamp(source_h - (region.y + region.h), 0, source_h - top - 2);
        int cw = source_w - left - right;
        int ch = source_h - top - bottom;
        if (cw & 1) right = std::max(0, right + 1);
        if (ch & 1) bottom = std::max(0, bottom + 1);
        if ((left > 0 || right > 0 || top > 0 || bottom > 0) && has_element("videocrop")) {
            crop_str = "videocrop left=" + std::to_string(left) +
                       " right=" + std::to_string(right) +
                       " top=" + std::to_string(top) +
                       " bottom=" + std::to_string(bottom) + " ! ";
        }
    }

    double scale = std::min({4096.0 / std::max(1, region.w), 2304.0 / std::max(1, region.h), 1.0});
    int out_w = std::max(2, static_cast<int>(region.w * scale) & ~1);
    int out_h = std::max(2, static_cast<int>(region.h * scale) & ~1);

    std::ostringstream vcaps;
    vcaps << "video/x-raw,format=I420,framerate=" << fps << "/1";
    if (scale < 1.0) {
        vcaps << ",width=" << out_w << ",height=" << out_h;
    }

    std::ostringstream desc;
    desc << video_src << " ! queue max-size-buffers=8 leaky=downstream ! "
         << "videoconvert ! " << crop_str << "videoconvert ! videoscale ! videorate ! " << vcaps.str() << " ! "
         << video_enc_str(profile, bitrate_bps) << " ! queue ! "
         << profile.muxer << " name=mux ! filesink location=\"" << output_path_ << "\"";

    // Only attach system audio if we actually resolved a monitor device!
    bool want_mic = mic_on;
    bool want_sys = sys_on && !sys_device.empty();
    bool use_audio = has_element("pulsesrc") && !profile.audio_enc.empty() && (want_mic || want_sys);
    if (use_audio) {
        desc << " audiomixer name=mix ! audioconvert ! audioresample ! "
             << audio_enc_str(profile) << " ! queue ! mux.";
        if (want_mic) {
            double vol = std::clamp(mic_volume / 100.0, 0.0, 1.5);
            desc << " pulsesrc do-timestamp=true provide-clock=false "
                 << (mic_device.empty() ? "" : ("device=\"" + mic_device + "\""))
                 << " ! queue ! audioconvert ! audioresample ! volume name=mic_vol volume=" << vol << " ! mix.";
        }
        if (want_sys) {
            double vol = std::clamp(sys_volume / 100.0, 0.0, 1.5);
            desc << " pulsesrc do-timestamp=true provide-clock=false device=\"" << sys_device << "\""
                 << " ! queue ! audioconvert ! audioresample ! volume name=sys_vol volume=" << vol << " ! mix.";
        }
    }

    std::string pipe_str = desc.str();
    std::fprintf(stderr, "[SnipRecorder] Pipeline: %s\n", pipe_str.c_str());

    GError* err = nullptr;
    GstElement* pipe = gst_parse_launch(pipe_str.c_str(), &err);
    if (!pipe) {
        std::string msg = err ? err->message : "Pipeline parse failed";
        if (err) g_error_free(err);
        fail("Pipeline error: " + msg);
        return;
    }

    mic_vol_el_ = gst_bin_get_by_name(GST_BIN(pipe), "mic_vol");
    sys_vol_el_ = gst_bin_get_by_name(GST_BIN(pipe), "sys_vol");

    if (GstElement* pwsrc = gst_bin_get_by_name(GST_BIN(pipe), "pwsrc")) {
        if (GstPad* pad = gst_element_get_static_pad(pwsrc, "src")) {
            gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER,
                [](GstPad*, GstPadProbeInfo*, gpointer data) -> GstPadProbeReturn {
                    auto* self = static_cast<ScreenRecorder*>(data);
                    self->got_first_buffer_ = true;
                    return GST_PAD_PROBE_REMOVE;
                }, this, nullptr);
            gst_object_unref(pad);
        }
        gst_object_unref(pwsrc);
    }

    GstBus* bus = gst_element_get_bus(pipe);
    gst_bus_add_signal_watch(bus);
    g_signal_connect(bus, "message::eos", G_CALLBACK(+[](GstBus*, GstMessage*, gpointer data) {
        auto* self = static_cast<ScreenRecorder*>(data);
        std::string path = self->output_path_;
        auto on_ok = self->on_complete_;
        auto on_err = self->on_error_;
        self->cleanup();
        if (!path.empty() && fs::exists(path) && on_ok) on_ok(path);
        else if (on_err) on_err("Recording file was not created");
    }), this);
    g_signal_connect(bus, "message::error", G_CALLBACK(+[](GstBus*, GstMessage* msg, gpointer data) {
        auto* self = static_cast<ScreenRecorder*>(data);
        GError* e = nullptr;
        gchar* dbg = nullptr;
        gst_message_parse_error(msg, &e, &dbg);
        std::string txt = e ? e->message : "Recording error";
        std::fprintf(stderr, "[SnipRecorder] GstError: %s (%s)\n", txt.c_str(), dbg ? dbg : "");
        if (dbg && *dbg) {
            std::string d(dbg);
            auto pos = d.find("reason");
            if (pos != std::string::npos) {
                txt += " [" + d.substr(pos) + "]";
            }
        }
        if (e) g_error_free(e);
        if (dbg) g_free(dbg);

        // If raw system-memory caps failed before any frame arrived, retry once with GL DMABuf upload->download
        if (is_wayland() && !self->tried_gl_fallback_ && !self->got_first_buffer_ &&
            self->pw_node_id_ != 0 && has_element("glupload") && has_element("gldownload")) {
            self->tried_gl_fallback_ = true;
            std::fprintf(stderr, "[SnipRecorder] Retrying PipeWire with glupload/gldownload for DMABuf...\n");
            if (self->pipeline_) {
                gst_element_set_state(self->pipeline_, GST_STATE_NULL);
                gst_object_unref(self->pipeline_);
                self->pipeline_ = nullptr;
            }
            if (self->mic_vol_el_) { gst_object_unref(self->mic_vol_el_); self->mic_vol_el_ = nullptr; }
            if (self->sys_vol_el_) { gst_object_unref(self->sys_vol_el_); self->sys_vol_el_ = nullptr; }

            std::ostringstream vsrc;
            vsrc << "pipewiresrc name=pwsrc path=" << self->pw_node_id_
                 << " client-name=SnipRecorder do-timestamp=true keepalive-time=1000";
            if (self->pipewire_fd_ >= 0) {
                vsrc << " fd=" << self->pipewire_fd_;
            }
            vsrc << " ! glupload ! glcolorconvert ! gldownload ! video/x-raw";
            self->launch_pipeline(self->active_profile_, vsrc.str(),
                                  self->active_region_, self->active_stream_w_, self->active_stream_h_, true,
                                  self->active_fps_, self->active_bitrate_,
                                  self->active_mic_on_, self->active_mic_dev_, self->active_mic_vol_,
                                  self->active_sys_on_, self->active_sys_dev_, self->active_sys_vol_);
            return;
        }

        auto on_err = self->on_error_;
        self->cleanup();
        if (on_err) on_err(txt);
    }), this);
    gst_object_unref(bus);

    if (gst_element_set_state(pipe, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        gst_element_set_state(pipe, GST_STATE_NULL);
        gst_object_unref(pipe);
        fail("Failed to start recording pipeline");
        return;
    }
    pipeline_ = pipe;
    if (on_started_) on_started_();
}

void ScreenRecorder::update_audio(bool mic_on, int mic_volume, bool sys_on, int sys_volume) {
    if (mic_vol_el_) g_object_set(mic_vol_el_, "volume", mic_on ? (mic_volume / 100.0) : 0.0, nullptr);
    if (sys_vol_el_) g_object_set(sys_vol_el_, "volume", sys_on ? (sys_volume / 100.0) : 0.0, nullptr);
}

void ScreenRecorder::pause() {
    if (pipeline_ && !paused_) {
        paused_ = true;
        gst_element_set_state(pipeline_, GST_STATE_PAUSED);
    }
}

void ScreenRecorder::resume() {
    if (pipeline_ && paused_) {
        paused_ = false;
        gst_element_set_state(pipeline_, GST_STATE_PLAYING);
    }
}

void ScreenRecorder::stop() {
    if (stopping_) return;
    stopping_ = true;
    if (!pipeline_) {
        close_portal_session();
        if (on_error_) on_error_("Recording was not active");
        return;
    }
    gst_element_send_event(pipeline_, gst_event_new_eos());
    force_timer_id_ = g_timeout_add_seconds(5, [](gpointer data) -> gboolean {
        auto* self = static_cast<ScreenRecorder*>(data);
        self->force_timer_id_ = 0;
        if (self->pipeline_ && self->stopping_) {
            std::string path = self->output_path_;
            auto on_ok = self->on_complete_;
            auto on_err = self->on_error_;
            self->cleanup();
            if (!path.empty() && fs::exists(path) && on_ok) on_ok(path);
            else if (on_err) on_err("Recording stopped without output");
        }
        return G_SOURCE_REMOVE;
    }, this);
}

void ScreenRecorder::fail(const std::string& msg) {
    auto cb = on_error_;
    cleanup();
    if (cb) cb(msg);
}

void ScreenRecorder::close_portal_session() {
    if (portal_session_.empty()) return;
    if (GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr)) {
        GVariant* r = g_dbus_connection_call_sync(
            bus, "org.freedesktop.portal.Desktop", portal_session_.c_str(),
            "org.freedesktop.portal.Session", "Close",
            nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr);
        if (r) g_variant_unref(r);
        g_object_unref(bus);
    }
    portal_session_.clear();
}

void ScreenRecorder::cleanup() {
    if (force_timer_id_) {
        g_source_remove(force_timer_id_);
        force_timer_id_ = 0;
    }
    if (mic_vol_el_) { gst_object_unref(mic_vol_el_); mic_vol_el_ = nullptr; }
    if (sys_vol_el_) { gst_object_unref(sys_vol_el_); sys_vol_el_ = nullptr; }
    if (pipeline_) {
        gst_element_set_state(pipeline_, GST_STATE_NULL);
        gst_object_unref(pipeline_);
        pipeline_ = nullptr;
    }
    if (pipewire_fd_ >= 0) {
        ::close(pipewire_fd_);
        pipewire_fd_ = -1;
    }
    close_portal_session();
}

} // namespace snip
