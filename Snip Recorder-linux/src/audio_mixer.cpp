#include "audio_mixer.hpp"

#include "ui.hpp"

#include <gst/gst.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace snip {

namespace {

constexpr int kBars = 28;

std::string run_cmd(const char* cmd) {
    std::string result;
    FILE* pipe = popen(cmd, "r");
    if (!pipe) return result;
    char buf[512];
    while (fgets(buf, sizeof(buf), pipe)) result += buf;
    pclose(pipe);
    return result;
}

// ---------- Native GTK 4 28-bar Level Meter ----------

struct _SnipMeter {
    GtkWidget parent_instance;
    double level;
};

G_DECLARE_FINAL_TYPE(SnipMeter, snip_meter, SNIP, METER, GtkWidget)
G_DEFINE_TYPE(SnipMeter, snip_meter, GTK_TYPE_WIDGET)

static void snip_meter_snapshot(GtkWidget* widget, GtkSnapshot* snapshot) {
    auto* self = SNIP_METER(widget);
    float w = static_cast<float>(gtk_widget_get_width(widget));
    float h = static_cast<float>(gtk_widget_get_height(widget));
    if (w <= 0.0f || h <= 0.0f) return;

    const float gap = 3.0f;
    float bar_w = std::max(2.0f, (w - gap * (kBars - 1)) / static_cast<float>(kBars));
    int lit = static_cast<int>(std::lround(self->level * kBars));
    float radius = std::min({4.0f, bar_w * 0.5f, h * 0.5f});

    auto accent = parse_rgba(palette().accent, 1.0f);
    auto unlit = parse_rgba(palette().high, 1.0f);

    graphene_rect_t rect;
    graphene_size_t corner;
    graphene_size_init(&corner, radius, radius);
    GskRoundedRect rr;

    for (int i = 0; i < kBars; ++i) {
        float x = static_cast<float>(i) * (bar_w + gap);
        graphene_rect_init(&rect, x, 0.0f, bar_w, h);
        gsk_rounded_rect_init(&rr, &rect, &corner, &corner, &corner, &corner);
        gtk_snapshot_push_rounded_clip(snapshot, &rr);
        gtk_snapshot_append_color(snapshot, i < lit ? &accent : &unlit, &rect);
        gtk_snapshot_pop(snapshot);
    }
}

static void snip_meter_class_init(SnipMeterClass* klass) {
    GTK_WIDGET_CLASS(klass)->snapshot = snip_meter_snapshot;
}

static void snip_meter_init(SnipMeter* self) {
    self->level = 0.0;
    gtk_widget_set_size_request(GTK_WIDGET(self), -1, 14);
    gtk_widget_set_hexpand(GTK_WIDGET(self), TRUE);
}

static void set_meter_level(SnipMeter* m, double level) {
    double clamped = std::clamp(level, 0.0, 1.0);
    if (std::abs(clamped - m->level) > 0.005) {
        m->level = clamped;
        gtk_widget_queue_draw(GTK_WIDGET(m));
    }
}

} // namespace

static std::vector<std::pair<std::string, std::string>> list_audio_pw_dump(const std::string& kind) {
    std::vector<std::pair<std::string, std::string>> items;
    std::string out = run_cmd("pw-dump 2>/dev/null");
    if (out.empty()) return items;

    const std::string target_class = (kind == "monitor") ? "\"Audio/Sink\"" : "\"Audio/Source\"";
    size_t pos = 0;
    while ((pos = out.find("\"media.class\": " + target_class, pos)) != std::string::npos) {
        size_t block_start = out.rfind('{', pos);
        size_t block_end = out.find('}', pos);
        if (block_start == std::string::npos || block_end == std::string::npos) {
            pos += target_class.size();
            continue;
        }
        std::string block = out.substr(block_start, block_end - block_start + 1);
        auto extract = [&](const std::string& key) -> std::string {
            std::string needle = "\"" + key + "\": \"";
            size_t k = block.find(needle);
            if (k == std::string::npos) return "";
            k += needle.size();
            size_t e = block.find('"', k);
            return (e == std::string::npos) ? "" : block.substr(k, e - k);
        };
        std::string name = extract("node.name");
        std::string desc = extract("node.description");
        if (desc.empty()) desc = extract("node.nick");
        if (desc.empty()) desc = name;
        if (!name.empty()) {
            if (kind == "monitor") name += ".monitor";
            bool dup = false;
            for (const auto& existing : items) {
                if (existing.first == name) { dup = true; break; }
            }
            if (!dup) items.push_back({name, desc});
        }
        pos = block_end + 1;
    }
    return items;
}

std::vector<std::pair<std::string, std::string>> list_audio_devices(const std::string& kind) {
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"", "Default device"});

    auto pw = list_audio_pw_dump(kind);
    if (!pw.empty()) {
        items.insert(items.end(), pw.begin(), pw.end());
        return items;
    }

    std::string out = run_cmd("pactl list short sources 2>/dev/null");
    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
        auto t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        auto t2 = line.find('\t', t1 + 1);
        std::string name = line.substr(t1 + 1, t2 == std::string::npos ? std::string::npos : t2 - t1 - 1);
        bool is_mon = (name.find(".monitor") != std::string::npos);
        if (kind == "monitor" && is_mon) {
            std::string label = name;
            auto pos = label.find(".monitor");
            if (pos != std::string::npos) label.erase(pos);
            items.push_back({name, label});
        } else if (kind == "input" && !is_mon) {
            items.push_back({name, name});
        }
    }
    return items;
}

std::string default_monitor_source() {
    std::string sink = run_cmd("pactl get-default-sink 2>/dev/null");
    while (!sink.empty() && (sink.back() == '\n' || sink.back() == '\r' || sink.back() == ' ')) {
        sink.pop_back();
    }
    if (!sink.empty()) return sink + ".monitor";
    auto mons = list_audio_devices("monitor");
    if (mons.size() > 1) return mons[1].first;
    return "";
}

struct AudioMixer::Channel {
    std::string kind;
    std::function<bool()> get_on;
    std::function<void(bool)> set_on;
    std::function<std::string()> get_id;
    std::function<void(const std::string&)> set_id;
    std::function<int()> get_vol;
    std::function<void(int)> set_vol;
    std::function<void()> changed;

    GtkWidget* view = nullptr;
    GtkWidget* toggle = nullptr;
    GtkWidget* state = nullptr;
    GtkWidget* dropdown = nullptr;
    GtkStringList* model = nullptr;
    GtkWidget* slider = nullptr;
    GtkWidget* percent = nullptr;
    SnipMeter* meter = nullptr;

    std::vector<std::pair<std::string, std::string>> devices;
    bool filling = false;
    bool failed = false;
    GstElement* pipeline = nullptr;
    double peak_db = -80.0;
    double level = 0.0;
    int heard = 0;
    int ticks = 0;

    Channel(const std::string& name, std::string k,
            std::function<bool()> g_on, std::function<void(bool)> s_on,
            std::function<std::string()> g_id, std::function<void(const std::string&)> s_id,
            std::function<int()> g_vol, std::function<void(int)> s_vol,
            std::function<void()> chg)
        : kind(std::move(k)), get_on(std::move(g_on)), set_on(std::move(s_on)),
          get_id(std::move(g_id)), set_id(std::move(s_id)),
          get_vol(std::move(g_vol)), set_vol(std::move(s_vol)), changed(std::move(chg)) {
        view = make_col(8);

        toggle = make_pill(name, [this]() {
            bool nv = !get_on();
            set_on(nv);
            paint_button(toggle, nv);
            release();
            changed();
        }, get_on());

        state = make_text("", "small", true, false);
        gtk_label_set_xalign(GTK_LABEL(state), 1.0f);

        GtkWidget* head = make_row(8);
        GtkWidget* spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_hexpand(spacer, TRUE);
        gtk_box_append(GTK_BOX(head), toggle);
        gtk_box_append(GTK_BOX(head), spacer);
        gtk_box_append(GTK_BOX(head), state);

        model = gtk_string_list_new(nullptr);
        dropdown = gtk_drop_down_new(G_LIST_MODEL(model), nullptr);
        gtk_widget_set_hexpand(dropdown, TRUE);
        fill_devices();
        g_signal_connect(dropdown, "notify::selected", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* c = static_cast<Channel*>(data);
            if (c->filling) return;
            guint idx = gtk_drop_down_get_selected(GTK_DROP_DOWN(c->dropdown));
            if (idx < c->devices.size()) {
                c->set_id(c->devices[idx].first);
                c->release();
                c->changed();
            }
        }), this);

        slider = make_slider(0.0, 100.0, static_cast<double>(get_vol()), 1.0);
        percent = make_text(std::to_string(get_vol()) + "%", "small", false, false);
        gtk_widget_set_size_request(percent, 40, -1);
        gtk_label_set_xalign(GTK_LABEL(percent), 1.0f);
        g_signal_connect(slider, "value-changed", G_CALLBACK(+[](GtkRange* range, gpointer data) {
            auto* c = static_cast<Channel*>(data);
            int v = static_cast<int>(std::lround(gtk_range_get_value(range)));
            c->set_vol(v);
            gtk_label_set_text(GTK_LABEL(c->percent), (std::to_string(v) + "%").c_str());
            c->changed();
        }), this);

        GtkWidget* vol_row = make_row(10);
        gtk_box_append(GTK_BOX(vol_row), slider);
        gtk_box_append(GTK_BOX(vol_row), percent);

        meter = SNIP_METER(g_object_new(snip_meter_get_type(), nullptr));
        palette().add_listener([this]() { gtk_widget_queue_draw(GTK_WIDGET(meter)); });

        gtk_box_append(GTK_BOX(view), head);
        gtk_box_append(GTK_BOX(view), dropdown);
        gtk_box_append(GTK_BOX(view), vol_row);
        gtk_box_append(GTK_BOX(view), GTK_WIDGET(meter));
    }

    ~Channel() { release(); }

    void fill_devices() {
        filling = true;
        devices = list_audio_devices(kind);
        guint n = g_list_model_get_n_items(G_LIST_MODEL(model));
        if (n > 0) gtk_string_list_splice(model, 0, n, nullptr);
        std::string cur = get_id();
        guint sel = 0;
        for (size_t i = 0; i < devices.size(); ++i) {
            gtk_string_list_append(model, devices[i].second.c_str());
            if (devices[i].first == cur) sel = static_cast<guint>(i);
        }
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), sel);
        filling = false;
    }

    std::string chosen_id() const {
        std::string cur = get_id();
        if (!cur.empty()) return cur;
        if (kind == "monitor") return default_monitor_source();
        return "";
    }

    void lock(bool locked) {
        gtk_widget_set_sensitive(dropdown, locked ? FALSE : TRUE);
    }

    void release() {
        if (pipeline) {
            gst_element_set_state(pipeline, GST_STATE_NULL);
            gst_object_unref(pipeline);
            pipeline = nullptr;
        }
        peak_db = -80.0;
        failed = false;
    }

    void open_pipeline() {
        GstElementFactory* f = gst_element_factory_find("pulsesrc");
        if (!f) { failed = true; return; }
        gst_object_unref(f);

        std::string dev = chosen_id();
        if (kind == "monitor" && dev.empty()) { failed = true; return; }
        std::string src = dev.empty() ? "pulsesrc" : ("pulsesrc device=\"" + dev + "\"");
        std::string desc = src + " ! audioconvert ! level name=lvl interval=50000000 post-messages=true ! fakesink sync=false";
        GError* err = nullptr;
        GstElement* pipe = gst_parse_launch(desc.c_str(), &err);
        if (!pipe) {
            if (err) g_error_free(err);
            failed = true;
            return;
        }
        GstBus* bus = gst_element_get_bus(pipe);
        gst_bus_add_signal_watch(bus);
        g_signal_connect(bus, "message::element", G_CALLBACK(+[](GstBus*, GstMessage* msg, gpointer data) {
            auto* c = static_cast<Channel*>(data);
            const GstStructure* st = gst_message_get_structure(msg);
            if (!st || !gst_structure_has_name(st, "level")) return;
            const GValue* arr_val = gst_structure_get_value(st, "peak");
            if (!arr_val || !GST_VALUE_HOLDS_LIST(arr_val)) return;
            guint len = gst_value_list_get_size(arr_val);
            double mx = -80.0;
            for (guint i = 0; i < len; ++i) {
                const GValue* item = gst_value_list_get_value(arr_val, i);
                if (G_VALUE_HOLDS_DOUBLE(item)) mx = std::max(mx, g_value_get_double(item));
            }
            c->peak_db = mx;
        }), this);
        g_signal_connect(bus, "message::error", G_CALLBACK(+[](GstBus*, GstMessage*, gpointer data) {
            auto* c = static_cast<Channel*>(data);
            c->release();
            c->failed = true;
        }), this);
        gst_object_unref(bus);

        if (gst_element_set_state(pipe, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
            gst_element_set_state(pipe, GST_STATE_NULL);
            gst_object_unref(pipe);
            failed = true;
            return;
        }
        pipeline = pipe;
        failed = false;
    }

    void update(bool shown) {
        ticks++;
        if (!shown || !get_on()) {
            if (pipeline) release();
            level = std::max(0.0, level - 0.1);
            set_meter_level(meter, level);
            gtk_label_set_text(GTK_LABEL(state), get_on() ? "" : "Off");
            return;
        }
        if (!pipeline && !failed) open_pipeline();
        else if (failed && ticks % 60 == 0) { failed = false; open_pipeline(); }

        double gain = static_cast<double>(get_vol()) / 100.0;
        double lin = (peak_db > -79.0) ? (std::pow(10.0, peak_db / 20.0) * gain) : 0.0;
        double target = (lin > 0.0) ? std::clamp(1.0 + 20.0 * std::log10(lin) / 50.0, 0.0, 1.0) : 0.0;
        level = std::max(target, level - 0.06);
        heard = (target > 0.05) ? 12 : std::max(0, heard - 1);
        set_meter_level(meter, level);
        gtk_label_set_text(GTK_LABEL(state), failed ? "Device unavailable" : (heard > 0 ? "Receiving audio" : "No sound"));
    }
};

AudioMixer::AudioMixer(std::function<bool()> window_shown) : window_shown_(std::move(window_shown)) {
    root_ = make_col(14);
    mic_ = std::make_unique<Channel>(
        "Microphone", "input",
        []() { return settings().mic; }, [](bool v) { settings().mic = v; },
        []() { return settings().mic_id; }, [](const std::string& v) { settings().mic_id = v; },
        []() { return settings().mic_volume; }, [](int v) { settings().mic_volume = v; },
        [this]() { emit_changed(); });
    sys_ = std::make_unique<Channel>(
        "System sound", "monitor",
        []() { return settings().sound; }, [](bool v) { settings().sound = v; },
        []() { return settings().speaker_id; }, [](const std::string& v) { settings().speaker_id = v; },
        []() { return settings().system_volume; }, [](int v) { settings().system_volume = v; },
        [this]() { emit_changed(); });

    gtk_box_append(GTK_BOX(root_), mic_->view);
    gtk_box_append(GTK_BOX(root_), sys_->view);
    timer_id_ = g_timeout_add(50, tick_trampoline, this);
}

AudioMixer::~AudioMixer() { stop(); }

void AudioMixer::on_changed(std::function<void()> fn) {
    changed_cbs_.push_back(std::move(fn));
}

void AudioMixer::emit_changed() {
    settings().save();
    for (auto& fn : changed_cbs_) fn();
}

std::string AudioMixer::mic_device() const { return mic_->chosen_id(); }
std::string AudioMixer::system_device() const { return sys_->chosen_id(); }

void AudioMixer::lock_devices(bool locked) {
    mic_->lock(locked);
    sys_->lock(locked);
}

void AudioMixer::stop() {
    if (timer_id_) {
        g_source_remove(timer_id_);
        timer_id_ = 0;
    }
    if (mic_) mic_->release();
    if (sys_) sys_->release();
}

gboolean AudioMixer::tick_trampoline(gpointer data) {
    auto* self = static_cast<AudioMixer*>(data);
    bool shown = self->window_shown_() && gtk_widget_get_mapped(self->root_);
    self->mic_->update(shown);
    self->sys_->update(shown);
    return G_SOURCE_CONTINUE;
}

} // namespace snip
