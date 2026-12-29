#pragma once

#include "monitors.hpp"

#include <gio/gio.h>
#include <gst/gst.h>

#include <functional>
#include <string>

namespace snip {

struct CodecProfile {
    std::string video_enc;
    std::string audio_enc;
    std::string muxer;
    std::string ext;
    bool is_h264 = false;
};

CodecProfile detect_codec_profile();
double probe_duration(const std::string& path);
void export_video(const std::string& source, const std::string& dest,
                  double start_s, double end_s, double duration_s, bool mute);

class ScreenRecorder {
public:
    ~ScreenRecorder();

    void start(const Rect& region, int source_w, int source_h,
               int fps, int bitrate_bps, bool show_cursor,
               bool mic_on, const std::string& mic_device, int mic_volume,
               bool sys_on, const std::string& sys_device, int sys_volume,
               std::function<void()> on_started,
               std::function<void(std::string)> on_complete,
               std::function<void(std::string)> on_error);

    void update_audio(bool mic_on, int mic_volume, bool sys_on, int sys_volume);
    void pause();
    void resume();
    void stop();

private:
    GstElement* pipeline_ = nullptr;
    GstElement* mic_vol_el_ = nullptr;
    GstElement* sys_vol_el_ = nullptr;
    std::string output_path_;
    std::string portal_session_;
    bool stopping_ = false;
    bool paused_ = false;
    guint force_timer_id_ = 0;
    std::function<void()> on_started_;
    std::function<void(std::string)> on_complete_;
    std::function<void(std::string)> on_error_;
    int pipewire_fd_ = -1;
    bool tried_gl_fallback_ = false;
    bool got_first_buffer_ = false;
    guint32 pw_node_id_ = 0;
    CodecProfile active_profile_;
    Rect active_region_{};
    int active_stream_w_ = 0;
    int active_stream_h_ = 0;
    int active_fps_ = 60;
    int active_bitrate_ = 14'000'000;
    bool active_mic_on_ = false;
    std::string active_mic_dev_;
    int active_mic_vol_ = 100;
    bool active_sys_on_ = true;
    std::string active_sys_dev_;
    int active_sys_vol_ = 100;

    void start_wayland_portal(const CodecProfile& profile, const Rect& region, int source_w, int source_h,
                              int fps, int bitrate_bps, bool show_cursor,
                              bool mic_on, const std::string& mic_device, int mic_volume,
                              bool sys_on, const std::string& sys_device, int sys_volume);

    void launch_pipeline(const CodecProfile& profile, const std::string& video_src,
                         const Rect& region, int source_w, int source_h, bool apply_crop,
                         int fps, int bitrate_bps,
                         bool mic_on, const std::string& mic_device, int mic_volume,
                         bool sys_on, const std::string& sys_device, int sys_volume);

    void fail(const std::string& msg);
    void close_portal_session();
    void cleanup();
};

} // namespace snip
