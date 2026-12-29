#include "ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace snip {

const std::array<ThemeDef, 8> kThemes = {{
    {"Prism", "#6A5CFF", "#3DB8FF"},
    {"Ember", "#FF4D6D", "#FFA23D"},
    {"Aurora", "#2EE6A8", "#3D7BFF"},
    {"Ocean", "#3D7BFF", "#2FD4E0"},
    {"Sakura", "#FF4FD8", "#A66BFF"},
    {"Mono", "#5A5F70", "#8A8FA0"},
    {"Matrix", "#0F9D4A", "#4CCB3F"},
    {"Sunset", "#A64DFF", "#FF7A45"},
}};

const std::array<const char*, 3> kPresets = {{"Standard", "High", "Ultra"}};

namespace {

Settings g_settings;
Palette g_palette;

fs::path config_path() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    fs::path base = (xdg && *xdg) ? fs::path(xdg) : (fs::path(g_get_home_dir()) / ".config");
    return base / "snip-recorder" / "settings.conf";
}

void parse_hex(const std::string& h, int& r, int& g, int& b) {
    unsigned int val = 0;
    std::string clean = (!h.empty() && h[0] == '#') ? h.substr(1) : h;
    std::sscanf(clean.c_str(), "%06x", &val);
    r = static_cast<int>((val >> 16) & 0xFF);
    g = static_cast<int>((val >> 8) & 0xFF);
    b = static_cast<int>(val & 0xFF);
}

struct ClickData {
    std::function<void()> fn;
};

void on_click_trampoline(GtkButton*, gpointer data) {
    auto* d = static_cast<ClickData*>(data);
    if (d && d->fn) d->fn();
}

void free_click_data(gpointer data, GClosure*) {
    delete static_cast<ClickData*>(data);
}

} // namespace

Settings& settings() { return g_settings; }
Palette& palette() { return g_palette; }

int Settings::bitrate() const {
    if (quality == 0) return 6'000'000;
    if (quality == 1) return 14'000'000;
    return ultra_mbps * 1'000'000;
}

std::string format_hotkey(unsigned int mods, const std::string& key) {
    std::string out;
    if (mods & 2) out += "Ctrl+";
    if (mods & 1) out += "Alt+";
    if (mods & 4) out += "Shift+";
    if (mods & 8) out += "Super+";
    if (key.size() == 1) {
        out += static_cast<char>(std::toupper(static_cast<unsigned char>(key[0])));
    } else {
        out += key;
    }
    return out;
}

std::string Settings::hot_text() const {
    return format_hotkey(hot_mods, hot_key);
}

void Settings::save() const {
    try {
        auto path = config_path();
        fs::create_directories(path.parent_path());
        std::ofstream f(path);
        if (!f) return;
        f << "video=" << (video ? 1 : 0) << "\n"
          << "mic=" << (mic ? 1 : 0) << "\n"
          << "sound=" << (sound ? 1 : 0) << "\n"
          << "cursor=" << (cursor ? 1 : 0) << "\n"
          << "fps=" << fps << "\n"
          << "theme=" << theme << "\n"
          << "quality=" << quality << "\n"
          << "ultra_mbps=" << ultra_mbps << "\n"
          << "countdown=" << countdown << "\n"
          << "mic_volume=" << mic_volume << "\n"
          << "system_volume=" << system_volume << "\n"
          << "mic_id=" << mic_id << "\n"
          << "speaker_id=" << speaker_id << "\n"
          << "hot_mods=" << hot_mods << "\n"
          << "hot_key=" << hot_key << "\n"
          << "folder=" << folder << "\n";
    } catch (...) {}
}

void Settings::load() {
    try {
        std::ifstream f(config_path());
        if (!f) return;
        std::string line;
        while (std::getline(f, line)) {
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            auto k = line.substr(0, eq);
            auto v = line.substr(eq + 1);
            if (k == "video") video = (v == "1");
            else if (k == "mic") mic = (v == "1");
            else if (k == "sound") sound = (v == "1");
            else if (k == "cursor") cursor = (v == "1");
            else if (k == "fps") fps = (std::atoi(v.c_str()) == 60) ? 60 : 30;
            else if (k == "theme") theme = std::clamp(std::atoi(v.c_str()), 0, static_cast<int>(kThemes.size()) - 1);
            else if (k == "quality") quality = std::clamp(std::atoi(v.c_str()), 0, 2);
            else if (k == "ultra_mbps") ultra_mbps = std::clamp(std::atoi(v.c_str()), ULTRA_MIN, ULTRA_MAX);
            else if (k == "countdown") countdown = std::atoi(v.c_str());
            else if (k == "mic_volume") mic_volume = std::clamp(std::atoi(v.c_str()), 0, 100);
            else if (k == "system_volume") system_volume = std::clamp(std::atoi(v.c_str()), 0, 100);
            else if (k == "mic_id") mic_id = v;
            else if (k == "speaker_id") speaker_id = v;
            else if (k == "hot_mods") hot_mods = static_cast<unsigned int>(std::strtoul(v.c_str(), nullptr, 10));
            else if (k == "hot_key") hot_key = v;
            else if (k == "folder") folder = v;
        }
    } catch (...) {}
}

std::string mix_hex(const std::string& a, const std::string& b, double t) {
    int ar, ag, ab, br, bg, bb;
    parse_hex(a, ar, ag, ab);
    parse_hex(b, br, bg, bb);
    int r = static_cast<int>(std::lround(ar * t + br * (1.0 - t)));
    int g = static_cast<int>(std::lround(ag * t + bg * (1.0 - t)));
    int bl = static_cast<int>(std::lround(ab * t + bb * (1.0 - t)));
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X",
                  std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(bl, 0, 255));
    return buf;
}

GdkRGBA parse_rgba(const std::string& hex, float alpha) {
    GdkRGBA c{};
    gdk_rgba_parse(&c, hex.c_str());
    c.alpha = alpha;
    return c;
}

void Palette::add_listener(std::function<void()> fn) {
    listeners_.push_back(std::move(fn));
}

void Palette::apply(int theme_index) {
    settings().theme = std::clamp(theme_index, 0, static_cast<int>(kThemes.size()) - 1);
    std::string seed = kThemes[settings().theme].a;
    accent = mix_hex(seed, "#FFFFFF", 0.5);
    on_accent = mix_hex(seed, "#000000", 0.3);
    surface = mix_hex(seed, "#101114", 0.05);
    container = mix_hex(seed, "#1C1D21", 0.08);
    high = mix_hex(seed, "#292A2F", 0.12);
    outline = mix_hex(seed, "#43444B", 0.18);
    on_surface = mix_hex(seed, "#E8E7EC", 0.06);
    muted = mix_hex(seed, "#A9A8B0", 0.15);
    install_css();
    for (auto& fn : listeners_) {
        if (fn) fn();
    }
}

void Palette::install_css() {
    GdkDisplay* display = gdk_display_get_default();
    if (!display) return;
    if (!provider_) {
        provider_ = gtk_css_provider_new();
        gtk_style_context_add_provider_for_display(
            display, GTK_STYLE_PROVIDER(provider_), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    std::ostringstream css;
    css << "window:not(.snip-overlay):not(.snip-frame):not(.snip-main) { background-color: " << surface << "; color: " << on_surface
        << "; font-family: 'Inter', 'Cantarell', 'Noto Sans', sans-serif; font-size: 14px; }\n"
        << "window.snip-main, window.snip-main.background { background: transparent; background-color: transparent; background-image: none; border: none; box-shadow: none; }\n"
        << ".app-root { background-color: " << surface << "; color: " << on_surface
        << "; border-radius: 8px; border: 1px solid " << outline
        << "; font-family: 'Inter', 'Cantarell', 'Noto Sans', sans-serif; font-size: 14px; }\n"
        << "window.snip-overlay, window.snip-overlay.background, window.snip-frame, window.snip-frame.background { background: transparent; background-color: transparent; background-image: none; border: none; box-shadow: none; }\n"
        << ".titlebar-surface { background-color: " << surface << "; }\n"
        << ".app-title { font-size: 14px; font-weight: 500; color: " << on_surface << "; }\n"
        << ".card { background-color: " << container << "; border-radius: 28px; padding: 18px; }\n"
        << ".card-heading { color: " << accent << "; font-size: 14px; font-weight: 600; }\n"
        << ".tabs-bar { background-color: " << container << "; border-radius: 28px; padding: 6px; }\n"
        << ".text-normal { color: " << on_surface << "; }\n"
        << ".text-muted { color: " << muted << "; }\n"
        << ".text-small { font-size: 12px; }\n"
        << ".text-status { font-size: 13px; color: " << muted << "; }\n"
        << ".clock-label { font-size: 64px; font-weight: 500; color: " << on_surface << "; }\n"
        << "button.pill { background-image: none; background-color: " << high << "; color: " << on_surface
        << "; border: 0px solid transparent; border-radius: 20px; padding: 9px 16px; min-height: 22px; box-shadow: none;"
        << " transition: opacity 120ms ease, border-radius 140ms ease, background-color 140ms ease; }\n"
        << "button.pill:hover { opacity: 0.85; }\n"
        << "button.pill:disabled { opacity: 0.4; }\n"
        << "button.pill.active { background-color: " << accent << "; color: " << on_accent << "; border-radius: 12px; }\n"
        << "button.pill.tab-btn { border-radius: 20px; font-weight: 500; }\n"
        << "button.pill.tab-btn.active { border-radius: 20px; }\n"
        << "button.pill.mode-tile { border-radius: 36px; padding: 18px 16px; }\n"
        << "button.pill.mode-tile.active { border-radius: 20px; }\n"
        << "button.pill.primary-cta { border-radius: 28px; padding: 14px 16px; font-size: 16px; font-weight: 500; }\n"
        << "button.pill.github-btn { border-radius: 16px; padding: 4px 12px; min-height: 24px; font-size: 12px; }\n"
        << "button.win-dot { background-image: none; border: none; border-radius: 8px; min-width: 16px; min-height: 16px; padding: 0; box-shadow: none; }\n"
        << "button.win-dot:hover { opacity: 0.82; }\n"
        << "button.dot-min { background-color: #D9BC7C; }\n"
        << "button.dot-max { background-color: #A6C07F; }\n"
        << "button.dot-close { background-color: #E67E80; }\n"
        << "button.swatch-btn { background-image: none; background-color: " << high << "; color: " << on_surface
        << "; border: 2px solid transparent; border-radius: 28px; padding: 4px; min-width: 76px; min-height: 76px; box-shadow: none; }\n"
        << "button.swatch-btn:hover { opacity: 0.88; }\n"
        << "button.swatch-btn.selected { border-color: " << accent << "; }\n"
        << "scale trough { background-color: " << outline << "; border-radius: 6px; min-height: 12px; border: none; }\n"
        << "scale highlight { background-color: " << accent << "; border-radius: 6px; min-height: 12px; border: none; }\n"
        << "scale slider { background-color: " << accent << "; background-image: none; border: 2px solid " << container
        << "; border-radius: 10px; min-width: 20px; min-height: 20px; box-shadow: none; margin: -4px 0; }\n"
        << "dropdown > button { background-image: none; background-color: " << high << "; color: " << on_surface
        << "; border: 1px solid transparent; border-radius: 16px; padding: 8px 14px; box-shadow: none; }\n"
        << "dropdown > button:hover { border-color: " << outline << "; }\n"
        << "popover > contents { background-color: " << container << "; color: " << on_surface
        << "; border: 1px solid " << outline << "; border-radius: 16px; padding: 4px; }\n"
        << "scrollbar { background: transparent; border: none; }\n"
        << "scrollbar trough { background: transparent; min-width: 10px; }\n"
        << "scrollbar slider { background-color: " << outline << "; border-radius: 4px; min-width: 7px; min-height: 32px; margin: 2px; border: none; }\n"
        << ".floating-bar { background-color: " << container << "; border: 1px solid " << outline
        << "; border-radius: 32px; padding: 10px 12px; }\n";

    auto data = css.str();
    gtk_css_provider_load_from_string(provider_, data.c_str());
}

GtkWidget* make_text(const std::string& text, const char* size, bool muted, bool wrap) {
    GtkWidget* lbl = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_widget_set_valign(lbl, GTK_ALIGN_CENTER);
    gtk_label_set_wrap(GTK_LABEL(lbl), wrap ? TRUE : FALSE);
    gtk_widget_add_css_class(lbl, muted ? "text-muted" : "text-normal");
    if (std::string(size) == "small") {
        gtk_widget_add_css_class(lbl, "text-small");
    } else if (std::string(size) == "status") {
        gtk_widget_add_css_class(lbl, "text-status");
    } else if (std::string(size) == "heading") {
        gtk_widget_remove_css_class(lbl, "text-normal");
        gtk_widget_add_css_class(lbl, "card-heading");
    } else if (std::string(size) == "clock") {
        gtk_widget_remove_css_class(lbl, "text-normal");
        gtk_widget_add_css_class(lbl, "clock-label");
        gtk_label_set_xalign(GTK_LABEL(lbl), 0.5f);
    }
    return lbl;
}

void paint_button(GtkWidget* btn, bool on) {
    if (on) gtk_widget_add_css_class(btn, "active");
    else gtk_widget_remove_css_class(btn, "active");
}

GtkWidget* make_pill(const std::string& label, std::function<void()> on_click, bool on,
                     const std::vector<const char*>& extra_classes) {
    GtkWidget* btn = gtk_button_new_with_label(label.c_str());
    gtk_widget_add_css_class(btn, "pill");
    for (const char* cls : extra_classes) gtk_widget_add_css_class(btn, cls);
    paint_button(btn, on);
    if (on_click) {
        auto* d = new ClickData{std::move(on_click)};
        g_signal_connect_data(btn, "clicked", G_CALLBACK(on_click_trampoline), d, free_click_data, static_cast<GConnectFlags>(0));
    }
    return btn;
}

GtkWidget* make_row(int spacing) {
    return gtk_box_new(GTK_ORIENTATION_HORIZONTAL, spacing);
}

GtkWidget* make_col(int spacing) {
    return gtk_box_new(GTK_ORIENTATION_VERTICAL, spacing);
}

struct ChoiceGroup {
    std::vector<GtkWidget*> buttons;
};

GtkWidget* make_choice(const std::vector<std::string>& names, int selected,
                       std::function<void(int)> pick, bool save_on_pick) {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    auto* group = new ChoiceGroup();
    for (size_t i = 0; i < names.size(); ++i) {
        int idx = static_cast<int>(i);
        GtkWidget* b = make_pill(names[i], [group, idx, pick, save_on_pick]() {
            for (size_t k = 0; k < group->buttons.size(); ++k) {
                paint_button(group->buttons[k], static_cast<int>(k) == idx);
            }
            if (pick) pick(idx);
            if (save_on_pick) settings().save();
        }, idx == selected);
        group->buttons.push_back(b);
        gtk_box_append(GTK_BOX(box), b);
    }
    g_object_set_data_full(G_OBJECT(box), "choice-group", group,
                           [](gpointer p) { delete static_cast<ChoiceGroup*>(p); });
    return box;
}

void select_choice(GtkWidget* box, int selected) {
    auto* group = static_cast<ChoiceGroup*>(g_object_get_data(G_OBJECT(box), "choice-group"));
    if (!group) return;
    for (size_t k = 0; k < group->buttons.size(); ++k) {
        paint_button(group->buttons[k], static_cast<int>(k) == selected);
    }
}

GtkWidget* make_section(const std::string& title, const std::vector<GtkWidget*>& items) {
    GtkWidget* card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(card, "card");
    gtk_box_append(GTK_BOX(card), make_text(title, "heading", false, false));
    for (GtkWidget* item : items) gtk_box_append(GTK_BOX(card), item);
    return card;
}

GtkWidget* make_setting(const std::string& label, GtkWidget* control) {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget* lbl = make_text(label, "normal", false, false);
    gtk_widget_set_hexpand(lbl, TRUE);
    gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(box), lbl);
    gtk_box_append(GTK_BOX(box), control);
    return box;
}

GtkWidget* make_tabs(const std::vector<std::string>& names, std::function<void(int)> open_tab) {
    GtkWidget* bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_set_homogeneous(GTK_BOX(bar), TRUE);
    gtk_widget_add_css_class(bar, "tabs-bar");
    auto* group = new ChoiceGroup();
    for (size_t i = 0; i < names.size(); ++i) {
        int idx = static_cast<int>(i);
        GtkWidget* b = make_pill(names[i], [group, idx, open_tab]() {
            for (size_t k = 0; k < group->buttons.size(); ++k) {
                paint_button(group->buttons[k], static_cast<int>(k) == idx);
            }
            if (open_tab) open_tab(idx);
        }, idx == 0, {"tab-btn"});
        gtk_widget_set_hexpand(b, TRUE);
        group->buttons.push_back(b);
        gtk_box_append(GTK_BOX(bar), b);
    }
    g_object_set_data_full(G_OBJECT(bar), "choice-group", group,
                           [](gpointer p) { delete static_cast<ChoiceGroup*>(p); });
    return bar;
}

GtkWidget* make_scroll(GtkWidget* child) {
    GtkWidget* sw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(sw, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), child);
    return sw;
}

GtkWidget* make_slider(double min_val, double max_val, double value, double step) {
    GtkAdjustment* adj = gtk_adjustment_new(value, min_val, max_val, step, step * 2.0, 0.0);
    GtkWidget* scale = gtk_scale_new(GTK_ORIENTATION_HORIZONTAL, adj);
    gtk_scale_set_draw_value(GTK_SCALE(scale), FALSE);
    gtk_widget_set_hexpand(scale, TRUE);
    return scale;
}

void open_url(const std::string& url) {
    g_app_info_launch_default_for_uri(url.c_str(), nullptr, nullptr);
}

void show_in_folder(const std::string& path) {
    auto uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
    if (uri) {
        GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
        if (bus) {
            const gchar* items[] = {uri, nullptr};
            GVariant* res = g_dbus_connection_call_sync(
                bus,
                "org.freedesktop.FileManager1",
                "/org/freedesktop/FileManager1",
                "org.freedesktop.FileManager1",
                "ShowItems",
                g_variant_new("(^ass)", items, ""),
                nullptr,
                G_DBUS_CALL_FLAGS_NONE,
                1000,
                nullptr,
                nullptr);
            g_object_unref(bus);
            if (res) {
                g_variant_unref(res);
                g_free(uri);
                return;
            }
        }
        g_free(uri);
    }
    auto folder = fs::path(path).parent_path().string();
    auto folder_uri = g_filename_to_uri(folder.c_str(), nullptr, nullptr);
    if (folder_uri) {
        g_app_info_launch_default_for_uri(folder_uri, nullptr, nullptr);
        g_free(folder_uri);
    }
}

} // namespace snip
