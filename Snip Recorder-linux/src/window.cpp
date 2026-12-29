#include "window.hpp"

#include "region_overlay.hpp"
#include "ui.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;

namespace snip {

namespace {

GtkWidget* make_swatch_dot(const char* color_a, const char* color_b) {
    GtkWidget* dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_size_request(dot, 36, 36);
    gtk_widget_set_halign(dot, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(dot, GTK_ALIGN_CENTER);

    std::string a = color_a, b = color_b;
    std::string cls = "swatch-dot-" + a.substr(1) + "-" + b.substr(1);
    std::string css = "." + cls + " { background-image: linear-gradient(135deg, " + a + ", " + b +
                      "); border-radius: 18px; min-width: 36px; min-height: 36px; }";
    GtkCssProvider* p = gtk_css_provider_new();
    gtk_css_provider_load_from_string(p, css.c_str());
    if (auto* d = gdk_display_get_default()) {
        gtk_style_context_add_provider_for_display(
            d, GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    g_object_unref(p);
    gtk_widget_add_css_class(dot, cls.c_str());
    return dot;
}

std::string find_logo_path() {
    std::error_code ec;
    fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) {
        // Portable archive: assets/ beside the program. Packages: ../share/icons.
        const fs::path dir = exe.parent_path();
        const fs::path beside = dir / "assets" / "logo.png";
        if (fs::exists(beside, ec)) return beside.string();
        const fs::path shared = dir.parent_path() / "share/icons/hicolor/256x256/apps" /
                                (std::string(SNIP_APP_ID) + ".png");
        if (fs::exists(shared, ec)) return shared.string();
    }
    // Running from the build folder during development
    const fs::path source = fs::path(SNIP_SOURCE_DIR) / "assets" / "logo.png";
    if (fs::exists(source, ec)) return source.string();
    return "";
}

struct ExportDone {
    MainWindow* self;
    std::string dest;
    std::string error;
};

} // namespace

MainWindow::MainWindow(GtkApplication* app) {
    settings().load();
    palette().apply(settings().theme);

    window_ = gtk_application_window_new(app);
    gtk_widget_add_css_class(window_, "snip-main");
    gtk_window_set_title(GTK_WINDOW(window_), "Snip Recorder");
    gtk_window_set_decorated(GTK_WINDOW(window_), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(window_), 460, 680);
    gtk_widget_set_size_request(window_, 420, 560);

    root_ = make_col(0);
    gtk_widget_add_css_class(root_, "app-root");
    gtk_widget_set_overflow(root_, GTK_OVERFLOW_HIDDEN);
    gtk_window_set_child(GTK_WINDOW(window_), root_);

    build_titlebar();

    status_ = make_text("Ready", "status", false, true);
    gtk_widget_set_margin_start(status_, 20);
    gtk_widget_set_margin_end(status_, 20);
    gtk_widget_set_margin_bottom(status_, 6);
    gtk_box_append(GTK_BOX(root_), status_);

    body_ = make_col(12);
    gtk_widget_set_margin_start(body_, 20);
    gtk_widget_set_margin_end(body_, 20);
    gtk_widget_set_margin_top(body_, 4);
    gtk_widget_set_margin_bottom(body_, 16);
    scroll_ = make_scroll(body_);
    gtk_box_append(GTK_BOX(root_), scroll_);

    home_ = make_col(12);
    record_ = make_col(14);
    gtk_box_append(GTK_BOX(body_), home_);
    gtk_box_append(GTK_BOX(body_), record_);

    result_ = make_col(10);
    gtk_widget_set_margin_start(result_, 20);
    gtk_widget_set_margin_end(result_, 20);
    gtk_widget_set_margin_top(result_, 4);
    gtk_widget_set_margin_bottom(result_, 16);
    gtk_widget_set_vexpand(result_, TRUE);
    gtk_widget_set_visible(result_, FALSE);
    gtk_box_append(GTK_BOX(root_), result_);

    home_audio_ = make_col(0);
    record_audio_ = make_col(0);
    mixer_ = std::make_unique<AudioMixer>([this]() {
        return window_ && gtk_widget_get_visible(window_);
    });
    mixer_->on_changed([this]() {
        if (is_recording_) {
            recorder_.update_audio(settings().mic, settings().mic_volume,
                                   settings().sound, settings().system_volume);
        }
    });
    place_mixer(home_audio_);

    build_home();
    build_record();
    build_result();

    new_btn_ = make_pill("New snip  (" + settings().hot_text() + ")", [this]() { new_snip(); }, true, {"primary-cta"});
    gtk_widget_set_hexpand(new_btn_, TRUE);
    footer_ = make_col(0);
    gtk_widget_set_margin_start(footer_, 20);
    gtk_widget_set_margin_end(footer_, 20);
    gtk_widget_set_margin_top(footer_, 10);
    gtk_widget_set_margin_bottom(footer_, 16);
    gtk_box_append(GTK_BOX(footer_), new_btn_);
    gtk_box_append(GTK_BOX(root_), footer_);

    // Key controller for custom shortcut capture + in-app hotkey
    GtkEventController* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state, gpointer data) -> gboolean {
        auto* self = static_cast<MainWindow*>(data);
        unsigned int mods = 0;
        if (state & GDK_ALT_MASK) mods |= 1;
        if (state & GDK_CONTROL_MASK) mods |= 2;
        if (state & GDK_SHIFT_MASK) mods |= 4;
        if (state & GDK_SUPER_MASK) mods |= 8;
        const char* raw_name = gdk_keyval_name(keyval);
        std::string name = raw_name ? raw_name : "";

        if (self->listening_) {
            if (keyval == GDK_KEY_Escape) { self->end_listening(); return TRUE; }
            bool is_fn = (name.size() >= 2 && name[0] == 'F' && std::isdigit(static_cast<unsigned char>(name[1])));
            bool is_plain = (name.size() == 1 && std::isalnum(static_cast<unsigned char>(name[0])));
            if (!is_fn && !(is_plain && (mods & 0b1011) != 0)) return TRUE;
            settings().hot_mods = mods;
            if (name.size() == 1) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
            settings().hot_key = name;
            settings().save();
            self->listening_ = false;
            gtk_label_set_text(GTK_LABEL(self->status_), "Shortcut updated");
            self->show_settings();
            return TRUE;
        }

        std::string up = name;
        std::string target = settings().hot_key;
        for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        for (char& c : target) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (!up.empty() && up == target && mods == settings().hot_mods) {
            self->toggle_hotkey();
            return TRUE;
        }
        return FALSE;
    }), this);
    gtk_widget_add_controller(window_, keys);

    g_signal_connect(window_, "close-request", G_CALLBACK(+[](GtkWindow*, gpointer data) -> gboolean {
        auto* self = static_cast<MainWindow*>(data);
        self->frame_.hide();
        self->stop_playback();
        if (self->rec_timer_id_) { g_source_remove(self->rec_timer_id_); self->rec_timer_id_ = 0; }
        if (self->mixer_) self->mixer_->stop();
        return FALSE;
    }), this);

    gtk_widget_set_visible(record_, FALSE);
    show_settings();
    sync_home();
}

MainWindow::~MainWindow() {
    frame_.hide();
    stop_playback();
    if (rec_timer_id_) g_source_remove(rec_timer_id_);
    if (countdown_id_) g_source_remove(countdown_id_);
    if (mixer_) mixer_->stop();
}

void MainWindow::present() {
    gtk_window_present(GTK_WINDOW(window_));
}

void MainWindow::build_titlebar() {
    GtkWidget* handle = gtk_window_handle_new();
    GtkWidget* bar = make_row(8);
    gtk_widget_add_css_class(bar, "titlebar-surface");
    gtk_widget_set_size_request(bar, -1, 48);
    gtk_widget_set_margin_start(bar, 16);
    gtk_widget_set_margin_end(bar, 16);

    GtkWidget* left = make_row(10);
    gtk_widget_set_valign(left, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(left, TRUE);
    std::string logo_path = find_logo_path();
    if (!logo_path.empty()) {
        // Use GtkImage with explicit pixel size so logo is crisp 22x22
        GtkWidget* logo = gtk_image_new_from_file(logo_path.c_str());
        gtk_image_set_pixel_size(GTK_IMAGE(logo), 22);
        gtk_widget_set_valign(logo, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(left), logo);
    }
    GtkWidget* title = gtk_label_new("Snip Recorder");
    gtk_widget_add_css_class(title, "app-title");
    gtk_box_append(GTK_BOX(left), title);

    GtkWidget* github = make_pill("GitHub", []() { open_url(SNIP_REPO_URL); }, false, {"github-btn"});
    gtk_widget_set_valign(github, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_end(github, 10);

    auto make_dot = [this](const char* cls, const char* tip, std::function<void()> cb) {
        GtkWidget* b = gtk_button_new();
        gtk_widget_add_css_class(b, "win-dot");
        gtk_widget_add_css_class(b, cls);
        gtk_widget_set_tooltip_text(b, tip);
        gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
        auto* fn = new std::function<void()>(std::move(cb));
        g_signal_connect_data(b, "clicked",
            G_CALLBACK(+[](GtkButton*, gpointer d) { (*static_cast<std::function<void()>*>(d))(); }),
            fn, [](gpointer d, GClosure*) { delete static_cast<std::function<void()>*>(d); },
            static_cast<GConnectFlags>(0));
        return b;
    };

    GtkWidget* dots = make_row(14);
    gtk_widget_set_valign(dots, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(dots), make_dot("dot-min", "Minimize", [this]() { gtk_window_minimize(GTK_WINDOW(window_)); }));
    gtk_box_append(GTK_BOX(dots), make_dot("dot-max", "Maximize", [this]() {
        if (gtk_window_is_maximized(GTK_WINDOW(window_))) gtk_window_unmaximize(GTK_WINDOW(window_));
        else gtk_window_maximize(GTK_WINDOW(window_));
    }));
    gtk_box_append(GTK_BOX(dots), make_dot("dot-close", "Close", [this]() { gtk_window_close(GTK_WINDOW(window_)); }));

    gtk_box_append(GTK_BOX(bar), left);
    gtk_box_append(GTK_BOX(bar), github);
    gtk_box_append(GTK_BOX(bar), dots);
    gtk_window_handle_set_child(GTK_WINDOW_HANDLE(handle), bar);
    gtk_box_append(GTK_BOX(root_), handle);
}

void MainWindow::build_home() {
    GtkWidget* tiles = make_row(10);
    gtk_box_set_homogeneous(GTK_BOX(tiles), TRUE);

    auto make_tile = [this](const char* icon_name, const char* label, bool is_video) {
        GtkWidget* b = make_pill("", [this, is_video]() { pick_mode(is_video); }, false, {"mode-tile"});
        GtkWidget* box = make_col(8);
        gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
        GtkWidget* icon = gtk_image_new_from_icon_name(icon_name);
        gtk_image_set_pixel_size(GTK_IMAGE(icon), 24);
        gtk_box_append(GTK_BOX(box), icon);
        gtk_box_append(GTK_BOX(box), gtk_label_new(label));
        gtk_button_set_child(GTK_BUTTON(b), box);
        gtk_widget_set_hexpand(b, TRUE);
        return b;
    };

    shot_tile_ = make_tile("camera-photo-symbolic", "Screenshot", false);
    video_tile_ = make_tile("camera-video-symbolic", "Video", true);
    gtk_box_append(GTK_BOX(tiles), shot_tile_);
    gtk_box_append(GTK_BOX(tiles), video_tile_);

    options_ = make_col(12);
    fps_choice_ = make_choice({"30 fps", "60 fps"}, settings().fps == 60 ? 1 : 0, [](int i) {
        settings().fps = (i == 1) ? 60 : 30;
    });
    quality_choice_ = make_choice({"Standard", "High", "Ultra"}, settings().quality, [this](int i) {
        settings().quality = i;
        sync_home();
    });

    size_label_ = make_text("", "small", true);
    ultra_label_ = make_text("");
    ultra_slider_ = make_slider(ULTRA_MIN, ULTRA_MAX, settings().ultra_mbps, 2.0);
    g_signal_connect(ultra_slider_, "value-changed", G_CALLBACK(+[](GtkRange* r, gpointer data) {
        auto* self = static_cast<MainWindow*>(data);
        int v = static_cast<int>(std::lround(gtk_range_get_value(r) / 2.0) * 2);
        settings().ultra_mbps = std::clamp(v, ULTRA_MIN, ULTRA_MAX);
        settings().save();
        self->show_bitrate();
    }), this);

    GtkWidget* sugg = make_row(8);
    for (auto [lbl, mbps] : {std::pair{"1080p: 28", 28}, {"2K: 40", 40}, {"4K: 70", 70}}) {
        gtk_box_append(GTK_BOX(sugg), make_pill(lbl, [this, mbps]() {
            gtk_range_set_value(GTK_RANGE(ultra_slider_), mbps);
        }));
    }

    ultra_box_ = make_col(8);
    gtk_box_append(GTK_BOX(ultra_box_), ultra_label_);
    gtk_box_append(GTK_BOX(ultra_box_), ultra_slider_);
    gtk_box_append(GTK_BOX(ultra_box_), make_text("Suggested for 60 fps (Mbps). Tap to apply:", "small", true));
    gtk_box_append(GTK_BOX(ultra_box_), sugg);
    gtk_box_append(GTK_BOX(ultra_box_), make_text(
        "Note: Ultra starts at " + std::to_string(ULTRA_MIN) +
        " Mbps. You can go higher, not lower. Higher values make bigger files and need a faster PC.", "small", true));

    static const int kCds[] = {0, 3, 5, 10};
    int cur_cd = 1;
    for (int i = 0; i < 4; ++i) if (kCds[i] == settings().countdown) cur_cd = i;
    GtkWidget* cd_choice = make_choice({"Off", "3s", "5s", "10s"}, cur_cd, [](int i) {
        settings().countdown = kCds[i];
    });
    GtkWidget* cursor_choice = make_choice({"Show", "Hide"}, settings().cursor ? 0 : 1, [](int i) {
        settings().cursor = (i == 0);
    });

    gtk_box_append(GTK_BOX(options_), make_section("Recording", {
        make_setting("Frame rate", fps_choice_),
        make_setting("Quality", quality_choice_),
        ultra_box_,
        size_label_,
        make_setting("Countdown", cd_choice),
        make_setting("Mouse pointer", cursor_choice),
        make_text(monitors_summary(), "small", true)
    }));
    gtk_box_append(GTK_BOX(options_), make_section("Audio", {home_audio_}));

    GtkWidget* capture_tab = make_col(12);
    gtk_box_append(GTK_BOX(capture_tab), tiles);
    gtk_box_append(GTK_BOX(capture_tab), options_);

    // More tab
    hot_label_ = make_text("");
    hot_btn_ = make_pill("Change", [this]() { toggle_listen(); });
    GtkWidget* hot_row = make_row(8);
    gtk_box_append(GTK_BOX(hot_row), hot_btn_);

    folder_label_ = make_text("", "small", false);
    GtkWidget* choose_btn = make_pill("Choose folder", [this]() { choose_folder(); });
    ask_btn_ = make_pill("Ask every time", [this]() {
        settings().folder.clear();
        settings().save();
        show_settings();
    });
    GtkWidget* folder_row = make_row(8);
    gtk_box_append(GTK_BOX(folder_row), choose_btn);
    gtk_box_append(GTK_BOX(folder_row), ask_btn_);

    GtkWidget* more_tab = make_col(12);
    gtk_box_append(GTK_BOX(more_tab), make_section("Shortcut", {
        hot_label_, hot_row,
        make_text("Tip: On Wayland, you can also bind `snip-recorder --toggle` in your desktop keyboard settings.", "small", true)
    }));
    gtk_box_append(GTK_BOX(more_tab), make_section("Save location", {folder_label_, folder_row}));

    // Theme tab: 4x2 grid
    GtkWidget* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);

    auto* swatches = new std::vector<GtkWidget*>();
    auto mark_theme = [swatches]() {
        for (size_t k = 0; k < swatches->size(); ++k) {
            if (static_cast<int>(k) == settings().theme) gtk_widget_add_css_class((*swatches)[k], "selected");
            else gtk_widget_remove_css_class((*swatches)[k], "selected");
        }
    };
    for (size_t i = 0; i < kThemes.size(); ++i) {
        int idx = static_cast<int>(i);
        GtkWidget* b = gtk_button_new();
        gtk_widget_add_css_class(b, "swatch-btn");
        GtkWidget* inner = make_col(6);
        gtk_widget_set_halign(inner, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(inner, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(inner), make_swatch_dot(kThemes[i].a, kThemes[i].b));
        GtkWidget* lbl = gtk_label_new(kThemes[i].name);
        gtk_widget_add_css_class(lbl, "text-small");
        gtk_box_append(GTK_BOX(inner), lbl);
        gtk_button_set_child(GTK_BUTTON(b), inner);
        auto* fn = new std::function<void()>([idx, mark_theme]() {
            palette().apply(idx);
            settings().save();
            mark_theme();
        });
        g_signal_connect_data(b, "clicked",
            G_CALLBACK(+[](GtkButton*, gpointer d) { (*static_cast<std::function<void()>*>(d))(); }),
            fn, [](gpointer d, GClosure*) { delete static_cast<std::function<void()>*>(d); },
            static_cast<GConnectFlags>(0));
        swatches->push_back(b);
        gtk_grid_attach(GTK_GRID(grid), b, static_cast<int>(i % 4), static_cast<int>(i / 4), 1, 1);
    }
    mark_theme();
    GtkWidget* theme_tab = make_section("Theme", {grid});

    auto* pages = new std::vector<GtkWidget*>{capture_tab, more_tab, theme_tab};
    gtk_box_append(GTK_BOX(home_), make_tabs({"Capture", "More", "Theme"}, [this, pages](int tab) {
        end_listening();
        for (size_t k = 0; k < pages->size(); ++k) {
            gtk_widget_set_visible((*pages)[k], static_cast<int>(k) == tab ? TRUE : FALSE);
        }
    }));
    gtk_box_append(GTK_BOX(home_), capture_tab);
    gtk_box_append(GTK_BOX(home_), more_tab);
    gtk_box_append(GTK_BOX(home_), theme_tab);
    gtk_widget_set_visible(more_tab, FALSE);
    gtk_widget_set_visible(theme_tab, FALSE);
}

void MainWindow::build_record() {
    clock_ = make_text("00:00", "clock", false, false);
    gtk_widget_set_halign(clock_, GTK_ALIGN_CENTER);

    start_btn_ = make_pill("Start", [this]() { start_recording(); }, true);
    pause_btn_ = make_pill("Pause", [this]() { toggle_pause(); });
    stop_btn_ = make_pill("Stop", [this]() { stop_recording(); });
    cancel_btn_ = make_pill("Cancel", [this]() { cancel_recording(); });

    GtkWidget* controls = make_row(8);
    gtk_widget_set_halign(controls, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(controls), start_btn_);
    gtk_box_append(GTK_BOX(controls), pause_btn_);
    gtk_box_append(GTK_BOX(controls), stop_btn_);
    gtk_box_append(GTK_BOX(controls), cancel_btn_);

    gtk_box_append(GTK_BOX(record_), clock_);
    gtk_box_append(GTK_BOX(record_), controls);
    gtk_box_append(GTK_BOX(record_), record_audio_);
}

void MainWindow::build_result() {
    picture_ = gtk_picture_new();
    gtk_picture_set_can_shrink(GTK_PICTURE(picture_), TRUE);
    gtk_widget_set_hexpand(picture_, TRUE);
    gtk_widget_set_vexpand(picture_, TRUE);

    timeline_ = std::make_unique<Timeline>();
    timeline_->on_seek([this](double t) { seek(t); });

    play_btn_ = make_pill("Play", [this]() { toggle_play(); }, true);
    GtkWidget* ec = make_row(8);
    gtk_box_append(GTK_BOX(ec), play_btn_);
    gtk_box_append(GTK_BOX(ec), make_pill("Set start", [this]() { timeline_->set_start(timeline_->position()); }));
    gtk_box_append(GTK_BOX(ec), make_pill("Set end", [this]() { timeline_->set_end(timeline_->position()); }));
    gtk_box_append(GTK_BOX(ec), make_pill("Reset trim", [this]() { timeline_->reset_trim(); }));

    editor_ = make_col(10);
    gtk_box_append(GTK_BOX(editor_), ec);
    gtk_box_append(GTK_BOX(editor_), timeline_->widget());

    save_btn_ = make_pill("Save", [this]() { save(false); }, true);
    save_as_btn_ = make_pill("Save as", [this]() { save(true); });
    mute_btn_ = make_pill("Mute audio", [this]() { set_mute(!mute_); });
    folder_btn_ = make_pill("Show in folder", [this]() {
        if (!saved_path_.empty()) show_in_folder(saved_path_);
    });
    gtk_widget_set_visible(folder_btn_, FALSE);

    GtkWidget* actions = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(actions), GTK_SELECTION_NONE);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(actions), 8);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(actions), 8);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(actions), 8);
    for (GtkWidget* b : {save_btn_, save_as_btn_, mute_btn_, folder_btn_,
                         make_pill("New snip", [this]() { new_snip(); }),
                         make_pill("Back", [this]() { show_page("home", 460, 680); })}) {
        gtk_flow_box_append(GTK_FLOW_BOX(actions), b);
    }

    gtk_box_append(GTK_BOX(result_), picture_);
    gtk_box_append(GTK_BOX(result_), editor_);
    gtk_box_append(GTK_BOX(result_), actions);
}

void MainWindow::place_mixer(GtkWidget* target) {
    GtkWidget* mw = mixer_->widget();
    GtkWidget* parent = gtk_widget_get_parent(mw);
    if (parent == target) return;
    g_object_ref(mw);
    if (parent) gtk_box_remove(GTK_BOX(parent), mw);
    gtk_box_append(GTK_BOX(target), mw);
    g_object_unref(mw);
}

void MainWindow::show_settings() {
    gtk_label_set_text(GTK_LABEL(hot_label_), listening_ ? "Press the new shortcut (Esc cancels)" : settings().hot_text().c_str());
    gtk_button_set_label(GTK_BUTTON(hot_btn_), listening_ ? "Cancel" : "Change");
    gtk_button_set_label(GTK_BUTTON(new_btn_), ("New snip  (" + settings().hot_text() + ")").c_str());
    gtk_label_set_text(GTK_LABEL(folder_label_), settings().folder.empty() ? "Ask every time" : settings().folder.c_str());
    paint_button(ask_btn_, settings().folder.empty());
}

void MainWindow::pick_mode(bool video) {
    settings().video = video;
    settings().save();
    sync_home();
}

void MainWindow::show_bitrate() {
    gtk_label_set_text(GTK_LABEL(ultra_label_), ("Ultra bitrate: " + std::to_string(settings().ultra_mbps) + " Mbps").c_str());
    double mb = settings().bitrate() / 1'000'000.0 * 7.5;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "About %.0f MB per minute of video", mb);
    gtk_label_set_text(GTK_LABEL(size_label_), buf);
}

void MainWindow::sync_home() {
    paint_button(shot_tile_, !settings().video);
    paint_button(video_tile_, settings().video);
    gtk_widget_set_visible(options_, settings().video ? TRUE : FALSE);
    select_choice(fps_choice_, settings().fps == 60 ? 1 : 0);
    select_choice(quality_choice_, settings().quality);
    gtk_widget_set_visible(ultra_box_, settings().quality == 2 ? TRUE : FALSE);
    show_bitrate();
}

void MainWindow::show_page(const std::string& page, int w, int h) {
    gtk_widget_set_visible(home_, page == "home" ? TRUE : FALSE);
    gtk_widget_set_visible(record_, page == "record" ? TRUE : FALSE);
    gtk_widget_set_visible(result_, page == "result" ? TRUE : FALSE);
    gtk_widget_set_visible(scroll_, page != "result" ? TRUE : FALSE);
    gtk_widget_set_visible(footer_, page == "home" ? TRUE : FALSE);

    if (page == "home") { sync_home(); place_mixer(home_audio_); }
    else end_listening();
    if (page == "record") place_mixer(record_audio_);
    if (page != "record") frame_.hide();
    if (page != "result") stop_playback();
    else if (!video_path_.empty() && !playhead_id_) {
        playhead_id_ = g_timeout_add(40, [](gpointer data) -> gboolean {
            auto* self = static_cast<MainWindow*>(data);
            if (!self->media_) { gtk_button_set_label(GTK_BUTTON(self->play_btn_), "Play"); return G_SOURCE_CONTINUE; }
            bool playing = gtk_media_stream_get_playing(self->media_);
            gtk_button_set_label(GTK_BUTTON(self->play_btn_), playing ? "Pause" : "Play");
            if (playing) {
                double at = static_cast<double>(gtk_media_stream_get_timestamp(self->media_)) / 1'000'000.0;
                if (at >= self->timeline_->end() && self->timeline_->end() > 0.0) {
                    gtk_media_stream_pause(self->media_);
                    at = self->timeline_->end();
                }
                self->timeline_->set_position(at);
            }
            return G_SOURCE_CONTINUE;
        }, this);
    }

    if (!gtk_window_is_maximized(GTK_WINDOW(window_))) {
        gtk_window_set_default_size(GTK_WINDOW(window_), w, h);
    }
}

void MainWindow::toggle_listen() {
    if (listening_) end_listening();
    else { listening_ = true; show_settings(); }
}

void MainWindow::end_listening() {
    if (!listening_) return;
    listening_ = false;
    show_settings();
}

void MainWindow::toggle_hotkey() {
    if (is_recording_) stop_recording();
    else new_snip();
}

void MainWindow::new_snip() {
    if (busy_) return;
    busy_ = true;
    end_listening();
    stop_playback();
    gtk_widget_set_visible(window_, FALSE);

    g_timeout_add(280, [](gpointer data) -> gboolean {
        auto* self = static_cast<MainWindow*>(data);
        select_region_async([self](std::optional<SnipResult> snip) {
            gtk_widget_set_visible(self->window_, TRUE);
            gtk_window_present(GTK_WINDOW(self->window_));
            self->busy_ = false;
            settings().save();
            if (!snip.has_value()) {
                self->show_page("home", 460, 680);
                return;
            }
            self->region_ = snip->area;
            self->source_w_ = snip->source_w;
            self->source_h_ = snip->source_h;
            self->saved_path_.clear();
            gtk_widget_set_visible(self->folder_btn_, FALSE);
            std::string dims = std::to_string(snip->area.w) + " × " + std::to_string(snip->area.h);
            gtk_label_set_text(GTK_LABEL(self->status_), dims.c_str());

            if (settings().video) {
                self->busy_ = true;
                gtk_label_set_text(GTK_LABEL(self->clock_), "00:00");
                gtk_widget_set_sensitive(self->start_btn_, TRUE);
                gtk_widget_set_sensitive(self->cancel_btn_, TRUE);
                gtk_widget_set_sensitive(self->pause_btn_, FALSE);
                gtk_widget_set_sensitive(self->stop_btn_, FALSE);
                self->video_path_.clear();
                self->show_page("record", 460, 620);
                self->frame_.show(self->region_, self->source_w_, self->source_h_);
                return;
            }

            // Screenshot mode: copy to clipboard and preview
            self->shot_path_ = snip->image_path;
            self->video_path_.clear();
            if (auto* d = gdk_display_get_default()) {
                GError* err = nullptr;
                GdkTexture* tex = gdk_texture_new_from_filename(snip->image_path.c_str(), &err);
                if (tex) {
                    gdk_clipboard_set_texture(gdk_display_get_clipboard(d), tex);
                    g_object_unref(tex);
                }
                if (err) g_error_free(err);
            }
            gtk_label_set_text(GTK_LABEL(self->status_), (dims + ", copied to clipboard").c_str());
            gtk_picture_set_filename(GTK_PICTURE(self->picture_), snip->image_path.c_str());
            gtk_widget_set_visible(self->editor_, FALSE);
            gtk_widget_set_visible(self->mute_btn_, FALSE);
            self->show_page("result", 800, 620);
        });
        return G_SOURCE_REMOVE;
    }, this);
}

void MainWindow::cancel_recording() {
    if (countdown_id_) { g_source_remove(countdown_id_); countdown_id_ = 0; }
    busy_ = false;
    show_page("home", 460, 680);
    gtk_label_set_text(GTK_LABEL(status_), "Ready");
}

void MainWindow::start_recording() {
    gtk_widget_set_sensitive(start_btn_, FALSE);
    gtk_widget_set_sensitive(cancel_btn_, FALSE);
    countdown_rem_ = settings().countdown;
    if (countdown_rem_ <= 0) {
        begin_capture();
        return;
    }
    gtk_label_set_text(GTK_LABEL(status_), ("Starting in " + std::to_string(countdown_rem_)).c_str());
    countdown_id_ = g_timeout_add_seconds(1, [](gpointer data) -> gboolean {
        auto* self = static_cast<MainWindow*>(data);
        self->countdown_rem_--;
        if (self->countdown_rem_ > 0) {
            gtk_label_set_text(GTK_LABEL(self->status_), ("Starting in " + std::to_string(self->countdown_rem_)).c_str());
            return G_SOURCE_CONTINUE;
        }
        self->countdown_id_ = 0;
        self->begin_capture();
        return G_SOURCE_REMOVE;
    }, this);
}

void MainWindow::begin_capture() {
    mixer_->lock_devices(true);
    is_recording_ = true;
    paused_ = false;
    seconds_ = 0;
    gtk_label_set_text(GTK_LABEL(clock_), "00:00");
    gtk_label_set_text(GTK_LABEL(status_), is_wayland() ? "Waiting for screen permission…" : ("Recording. " + settings().hot_text() + " stops.").c_str());
    gtk_widget_set_sensitive(pause_btn_, FALSE);
    gtk_widget_set_sensitive(stop_btn_, TRUE);
    gtk_button_set_label(GTK_BUTTON(pause_btn_), "Pause");

    recorder_.start(
        region_, source_w_, source_h_,
        settings().fps, settings().bitrate(), settings().cursor,
        settings().mic, mixer_->mic_device(), settings().mic_volume,
        settings().sound, mixer_->system_device(), settings().system_volume,
        [this]() {
            gtk_label_set_text(GTK_LABEL(status_), ("Recording. " + settings().hot_text() + " stops.").c_str());
            gtk_widget_set_sensitive(pause_btn_, TRUE);
            gtk_widget_set_sensitive(stop_btn_, TRUE);
            if (!rec_timer_id_) {
                rec_timer_id_ = g_timeout_add_seconds(1, [](gpointer data) -> gboolean {
                    auto* self = static_cast<MainWindow*>(data);
                    if (!self->is_recording_ || self->paused_) return G_SOURCE_CONTINUE;
                    self->seconds_++;
                    char buf[16];
                    std::snprintf(buf, sizeof(buf), "%02d:%02d", self->seconds_ / 60, self->seconds_ % 60);
                    gtk_label_set_text(GTK_LABEL(self->clock_), buf);
                    return G_SOURCE_CONTINUE;
                }, this);
            }
        },
        [this](const std::string& p) { on_recording_complete(p); },
        [this](const std::string& e) { on_recording_failed(e); });
}

void MainWindow::toggle_pause() {
    paused_ = !paused_;
    if (paused_) { recorder_.pause(); gtk_button_set_label(GTK_BUTTON(pause_btn_), "Resume"); }
    else { recorder_.resume(); gtk_button_set_label(GTK_BUTTON(pause_btn_), "Pause"); }
}

void MainWindow::stop_recording() {
    gtk_widget_set_sensitive(pause_btn_, FALSE);
    gtk_widget_set_sensitive(stop_btn_, FALSE);
    if (rec_timer_id_) { g_source_remove(rec_timer_id_); rec_timer_id_ = 0; }
    recorder_.stop();
}

void MainWindow::reset_recording_state() {
    if (rec_timer_id_) { g_source_remove(rec_timer_id_); rec_timer_id_ = 0; }
    is_recording_ = false;
    busy_ = false;
    paused_ = false;
    mixer_->lock_devices(false);
    gtk_widget_set_sensitive(pause_btn_, FALSE);
    gtk_widget_set_sensitive(stop_btn_, FALSE);
    gtk_button_set_label(GTK_BUTTON(pause_btn_), "Pause");
}

void MainWindow::on_recording_complete(const std::string& path) {
    reset_recording_state();
    video_path_ = path;
    shot_path_.clear();
    duration_ = probe_duration(path);
    if (duration_ <= 0.0) duration_ = static_cast<double>(seconds_);

    if (media_) { g_object_unref(media_); media_ = nullptr; }
    media_ = gtk_media_file_new_for_filename(path.c_str());
    if (media_) {
        gtk_media_stream_set_muted(media_, mute_ ? TRUE : FALSE);
        gtk_picture_set_paintable(GTK_PICTURE(picture_), GDK_PAINTABLE(media_));
    }
    gtk_widget_set_visible(editor_, TRUE);
    gtk_widget_set_visible(mute_btn_, TRUE);
    set_mute(false);
    gtk_label_set_text(GTK_LABEL(status_), "Drag the handles to trim, then save");
    show_page("result", 900, 760);
    timeline_->load(path, duration_);
}

void MainWindow::on_recording_failed(const std::string& msg) {
    reset_recording_state();
    show_page("home", 460, 680);
    gtk_label_set_text(GTK_LABEL(status_), msg.c_str());
}

void MainWindow::stop_playback() {
    if (media_) gtk_media_stream_pause(media_);
    if (playhead_id_) { g_source_remove(playhead_id_); playhead_id_ = 0; }
}

void MainWindow::toggle_play() {
    if (!media_) return;
    if (gtk_media_stream_get_playing(media_)) { gtk_media_stream_pause(media_); return; }
    double at = timeline_->position();
    if (at < timeline_->start() || at >= timeline_->end() - 0.05) seek(timeline_->start());
    gtk_media_stream_play(media_);
}

void MainWindow::seek(double seconds) {
    timeline_->set_position(seconds);
    if (media_) gtk_media_stream_seek(media_, static_cast<gint64>(std::max(0.0, seconds) * 1'000'000.0));
}

void MainWindow::set_mute(bool mute) {
    mute_ = mute;
    paint_button(mute_btn_, mute);
    gtk_button_set_label(GTK_BUTTON(mute_btn_), mute ? "Audio muted" : "Mute audio");
    if (media_) gtk_media_stream_set_muted(media_, mute ? TRUE : FALSE);
}

void MainWindow::choose_folder() {
    GtkFileDialog* dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Choose default save folder");
    gtk_file_dialog_select_folder(dlg, GTK_WINDOW(window_), nullptr, [](GObject* src, GAsyncResult* res, gpointer data) {
        auto* self = static_cast<MainWindow*>(data);
        GFile* folder = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(src), res, nullptr);
        if (folder) {
            if (char* p = g_file_get_path(folder)) {
                settings().folder = p;
                settings().save();
                self->show_settings();
                g_free(p);
            }
            g_object_unref(folder);
        }
    }, this);
    g_object_unref(dlg);
}

void MainWindow::save(bool ask) {
    bool is_video = !video_path_.empty();
    std::string source = is_video ? video_path_ : shot_path_;
    if (source.empty() || !fs::exists(source)) return;
    fs::path sp(source);
    std::string base = sp.stem().string();
    std::string ext = sp.extension().string();
    double start_s = timeline_->start();
    double end_s = timeline_->end();
    double dur_s = duration_;
    bool mute = is_video && mute_;

    if (!ask && !settings().folder.empty()) {
        fs::create_directories(settings().folder);
        fs::path dest = fs::path(settings().folder) / (base + ext);
        int idx = 1;
        while (fs::exists(dest)) {
            dest = fs::path(settings().folder) / (base + "_" + std::to_string(idx++) + ext);
        }
        do_export(source, dest.string(), is_video, start_s, end_s, dur_s, mute);
        return;
    }

    GtkFileDialog* dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Save as");
    gtk_file_dialog_set_initial_name(dlg, (base + ext).c_str());

    struct SaveCtx { MainWindow* self; std::string source; bool is_video; double s, e, d; bool m; };
    auto* ctx = new SaveCtx{this, source, is_video, start_s, end_s, dur_s, mute};
    gtk_file_dialog_save(dlg, GTK_WINDOW(window_), nullptr, [](GObject* src, GAsyncResult* res, gpointer data) {
        auto* c = static_cast<SaveCtx*>(data);
        GFile* gf = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, nullptr);
        if (gf) {
            if (char* p = g_file_get_path(gf)) {
                c->self->do_export(c->source, p, c->is_video, c->s, c->e, c->d, c->m);
                g_free(p);
            }
            g_object_unref(gf);
        }
        delete c;
    }, ctx);
    g_object_unref(dlg);
}

void MainWindow::do_export(const std::string& source, const std::string& dest, bool is_video,
                           double start_s, double end_s, double dur_s, bool mute) {
    gtk_widget_set_sensitive(save_btn_, FALSE);
    gtk_widget_set_sensitive(save_as_btn_, FALSE);
    gtk_label_set_text(GTK_LABEL(status_), "Saving…");

    std::thread([this, source, dest, is_video, start_s, end_s, dur_s, mute]() {
        std::string err;
        try {
            if (!is_video) fs::copy_file(source, dest, fs::copy_options::overwrite_existing);
            else export_video(source, dest, start_s, end_s, dur_s, mute);
        } catch (const std::exception& e) {
            err = e.what();
        }
        auto* done = new ExportDone{this, dest, err};
        g_idle_add([](gpointer data) -> gboolean {
            auto* d = static_cast<ExportDone*>(data);
            gtk_widget_set_sensitive(d->self->save_btn_, TRUE);
            gtk_widget_set_sensitive(d->self->save_as_btn_, TRUE);
            if (!d->error.empty()) {
                gtk_label_set_text(GTK_LABEL(d->self->status_), ("Save failed: " + d->error).c_str());
            } else {
                d->self->saved_path_ = d->dest;
                gtk_widget_set_visible(d->self->folder_btn_, TRUE);
                gtk_label_set_text(GTK_LABEL(d->self->status_), ("Saved to " + d->dest).c_str());
            }
            delete d;
            return G_SOURCE_REMOVE;
        }, done);
    }).detach();
}

} // namespace snip
