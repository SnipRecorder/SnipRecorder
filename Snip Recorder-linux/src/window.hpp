#pragma once

#include "audio_mixer.hpp"
#include "monitors.hpp"
#include "recorder.hpp"
#include "recording_frame.hpp"
#include "timeline.hpp"

#include <gtk/gtk.h>

#include <memory>
#include <string>

namespace snip {

class MainWindow {
public:
    explicit MainWindow(GtkApplication* app);
    ~MainWindow();

    void present();
    void toggle_hotkey();
    void new_snip();

private:
    GtkWidget* window_ = nullptr;
    GtkWidget* root_ = nullptr;
    GtkWidget* status_ = nullptr;
    GtkWidget* scroll_ = nullptr;
    GtkWidget* body_ = nullptr;
    GtkWidget* home_ = nullptr;
    GtkWidget* record_ = nullptr;
    GtkWidget* result_ = nullptr;
    GtkWidget* footer_ = nullptr;

    // Home controls
    GtkWidget* shot_tile_ = nullptr;
    GtkWidget* video_tile_ = nullptr;
    GtkWidget* options_ = nullptr;
    GtkWidget* fps_choice_ = nullptr;
    GtkWidget* quality_choice_ = nullptr;
    GtkWidget* ultra_box_ = nullptr;
    GtkWidget* ultra_label_ = nullptr;
    GtkWidget* ultra_slider_ = nullptr;
    GtkWidget* size_label_ = nullptr;
    GtkWidget* home_audio_ = nullptr;
    GtkWidget* hot_label_ = nullptr;
    GtkWidget* hot_btn_ = nullptr;
    GtkWidget* folder_label_ = nullptr;
    GtkWidget* ask_btn_ = nullptr;
    GtkWidget* new_btn_ = nullptr;

    // Record controls
    GtkWidget* clock_ = nullptr;
    GtkWidget* start_btn_ = nullptr;
    GtkWidget* pause_btn_ = nullptr;
    GtkWidget* stop_btn_ = nullptr;
    GtkWidget* cancel_btn_ = nullptr;
    GtkWidget* record_audio_ = nullptr;

    // Result controls
    GtkWidget* picture_ = nullptr;
    GtkWidget* editor_ = nullptr;
    GtkWidget* play_btn_ = nullptr;
    GtkWidget* save_btn_ = nullptr;
    GtkWidget* save_as_btn_ = nullptr;
    GtkWidget* mute_btn_ = nullptr;
    GtkWidget* folder_btn_ = nullptr;

    std::unique_ptr<AudioMixer> mixer_;
    std::unique_ptr<Timeline> timeline_;
    ScreenRecorder recorder_;
    RecordingFrame frame_;
    GtkMediaStream* media_ = nullptr;

    Rect region_{0, 0, 1920, 1080};
    int source_w_ = 1920;
    int source_h_ = 1080;
    bool busy_ = false;
    bool is_recording_ = false;
    bool paused_ = false;
    bool listening_ = false;
    bool mute_ = false;
    int seconds_ = 0;
    guint rec_timer_id_ = 0;
    guint countdown_id_ = 0;
    guint playhead_id_ = 0;
    int countdown_rem_ = 0;
    double duration_ = 0.0;
    std::string shot_path_;
    std::string video_path_;
    std::string saved_path_;

    void build_titlebar();
    void build_home();
    void build_record();
    void build_result();
    void place_mixer(GtkWidget* target);
    void show_settings();
    void sync_home();
    void show_bitrate();
    void show_page(const std::string& page, int w, int h);
    void pick_mode(bool video);
    void toggle_listen();
    void end_listening();
    void start_recording();
    void begin_capture();
    void cancel_recording();
    void toggle_pause();
    void stop_recording();
    void reset_recording_state();
    void on_recording_complete(const std::string& path);
    void on_recording_failed(const std::string& msg);
    void toggle_play();
    void stop_playback();
    void seek(double seconds);
    void set_mute(bool mute);
    void choose_folder();
    void save(bool ask);
    void do_export(const std::string& source, const std::string& dest, bool is_video,
                   double start_s, double end_s, double dur_s, bool mute);
};

} // namespace snip
