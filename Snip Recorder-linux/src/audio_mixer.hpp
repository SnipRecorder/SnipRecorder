#pragma once

#include <gtk/gtk.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace snip {

std::vector<std::pair<std::string, std::string>> list_audio_devices(const std::string& kind);
std::string default_monitor_source();

class AudioMixer {
public:
    explicit AudioMixer(std::function<bool()> window_shown);
    ~AudioMixer();

    GtkWidget* widget() const { return root_; }
    void on_changed(std::function<void()> fn);
    std::string mic_device() const;
    std::string system_device() const;
    void lock_devices(bool locked);
    void stop();

private:
    struct Channel;
    GtkWidget* root_ = nullptr;
    std::function<bool()> window_shown_;
    std::vector<std::function<void()>> changed_cbs_;
    std::unique_ptr<Channel> mic_;
    std::unique_ptr<Channel> sys_;
    guint timer_id_ = 0;

    void emit_changed();
    static gboolean tick_trampoline(gpointer data);
};

} // namespace snip
