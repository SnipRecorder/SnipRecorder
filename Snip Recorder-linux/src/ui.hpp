#pragma once

#include <gtk/gtk.h>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace snip {

constexpr int ULTRA_MIN = 28;
constexpr int ULTRA_MAX = 100;

struct ThemeDef {
    const char* name;
    const char* a;
    const char* b;
};

extern const std::array<ThemeDef, 8> kThemes;
extern const std::array<const char*, 3> kPresets;

struct Settings {
    bool video = true;
    bool mic = false;
    bool sound = true;
    bool cursor = true;
    int fps = 60;
    int theme = 0;
    int quality = 1; // 0 Standard, 1 High, 2 Ultra
    int ultra_mbps = ULTRA_MIN;
    int countdown = 3;
    int mic_volume = 100;
    int system_volume = 100;
    std::string mic_id;
    std::string speaker_id;
    unsigned int hot_mods = 0x0001 | 0x0002; // Alt | Ctrl
    std::string hot_key = "S";
    std::string folder;

    int bitrate() const;
    std::string hot_text() const;
    void save() const;
    void load();
};

Settings& settings();
std::string format_hotkey(unsigned int mods, const std::string& key);

struct Palette {
    std::string accent = "#B4ADFF";
    std::string on_accent = "#1F1B4C";
    std::string surface = "#14151B";
    std::string container = "#22232B";
    std::string high = "#30313A";
    std::string outline = "#4A4B56";
    std::string on_surface = "#E8E7EC";
    std::string muted = "#A5A4B0";

    void apply(int theme_index);
    void add_listener(std::function<void()> fn);

private:
    GtkCssProvider* provider_ = nullptr;
    std::vector<std::function<void()>> listeners_;
    void install_css();
};

Palette& palette();

// Color helpers
GdkRGBA parse_rgba(const std::string& hex, float alpha = 1.0f);
std::string mix_hex(const std::string& a, const std::string& b, double t);

// Widget helpers matching Windows Ui.cs
GtkWidget* make_text(const std::string& text, const char* size = "normal", bool muted = false, bool wrap = true);
void paint_button(GtkWidget* btn, bool on);
GtkWidget* make_pill(const std::string& label, std::function<void()> on_click = {}, bool on = false,
                     const std::vector<const char*>& extra_classes = {});
GtkWidget* make_row(int spacing = 8);
GtkWidget* make_col(int spacing = 12);
GtkWidget* make_choice(const std::vector<std::string>& names, int selected,
                       std::function<void(int)> pick, bool save_on_pick = true);
void select_choice(GtkWidget* box, int selected);
GtkWidget* make_section(const std::string& title, const std::vector<GtkWidget*>& items);
GtkWidget* make_setting(const std::string& label, GtkWidget* control);
GtkWidget* make_tabs(const std::vector<std::string>& names, std::function<void(int)> open_tab);
GtkWidget* make_scroll(GtkWidget* child);
GtkWidget* make_slider(double min_val, double max_val, double value, double step = 1.0);

void open_url(const std::string& url);
void show_in_folder(const std::string& path);

} // namespace snip
