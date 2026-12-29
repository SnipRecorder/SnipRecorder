#include "timeline.hpp"

#include "ui.hpp"

#include <gst/gst.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;

namespace snip {

namespace {

constexpr float kHandle = 14.0f;
constexpr float kTrackH = 64.0f;
constexpr int kFrames = 10;

std::string fmt_time(double seconds) {
    double s = std::max(0.0, seconds);
    int mins = static_cast<int>(s / 60.0);
    double rem = s - mins * 60.0;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d:%04.1f", mins, rem);
    return buf;
}

struct _SnipTimelineCanvas {
    GtkWidget parent_instance;
    Timeline* owner;
};

G_DECLARE_FINAL_TYPE(SnipTimelineCanvas, snip_timeline_canvas, SNIP, TIMELINE_CANVAS, GtkWidget)
G_DEFINE_TYPE(SnipTimelineCanvas, snip_timeline_canvas, GTK_TYPE_WIDGET)

static void snip_timeline_canvas_snapshot(GtkWidget* widget, GtkSnapshot* snapshot) {
    auto* self = SNIP_TIMELINE_CANVAS(widget);
    if (self->owner) {
        self->owner->snapshot(snapshot, static_cast<float>(gtk_widget_get_width(widget)),
                              static_cast<float>(gtk_widget_get_height(widget)));
    }
}

static void snip_timeline_canvas_class_init(SnipTimelineCanvasClass* klass) {
    GTK_WIDGET_CLASS(klass)->snapshot = snip_timeline_canvas_snapshot;
}

static void snip_timeline_canvas_init(SnipTimelineCanvas* self) {
    self->owner = nullptr;
    gtk_widget_set_size_request(GTK_WIDGET(self), -1, static_cast<int>(kTrackH));
    gtk_widget_set_hexpand(GTK_WIDGET(self), TRUE);
}

struct ThumbsPayload {
    Timeline* self;
    int gen;
    std::vector<GdkTexture*> thumbs;
};

} // namespace

Timeline::Timeline() {
    root_ = make_col(6);
    auto* cv = SNIP_TIMELINE_CANVAS(g_object_new(snip_timeline_canvas_get_type(), nullptr));
    cv->owner = this;
    canvas_ = GTK_WIDGET(cv);
    times_ = make_text("", "small", true, false);

    gtk_box_append(GTK_BOX(root_), canvas_);
    gtk_box_append(GTK_BOX(root_), times_);

    GtkGesture* drag = gtk_gesture_drag_new();
    g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkGestureDrag*, double x, double, gpointer data) {
        auto* self = static_cast<Timeline*>(data);
        self->drag_start_x_ = x;
        double sx = self->x_of(self->start_);
        double ex = self->x_of(self->end_);
        if (x >= sx - kHandle - 4 && x <= sx + 4) self->drag_mode_ = 1;
        else if (x >= ex - 4 && x <= ex + kHandle + 4) self->drag_mode_ = 2;
        else self->drag_mode_ = 3;
        self->move_to(x);
    }), this);
    g_signal_connect(drag, "drag-update", G_CALLBACK(+[](GtkGestureDrag*, double dx, double, gpointer data) {
        auto* self = static_cast<Timeline*>(data);
        if (self->drag_mode_ != 0) self->move_to(self->drag_start_x_ + dx);
    }), this);
    g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkGestureDrag*, double, double, gpointer data) {
        static_cast<Timeline*>(data)->drag_mode_ = 0;
    }), this);
    gtk_widget_add_controller(canvas_, GTK_EVENT_CONTROLLER(drag));

    palette().add_listener([this]() { gtk_widget_queue_draw(canvas_); });
    update_label();
}

Timeline::~Timeline() {
    load_gen_++;
    clear_thumbs();
}

void Timeline::clear_thumbs() {
    for (GdkTexture* t : thumbs_) {
        if (t) g_object_unref(t);
    }
    thumbs_.clear();
}

void Timeline::on_seek(std::function<void(double)> fn) {
    seek_cbs_.push_back(std::move(fn));
}

void Timeline::set_position(double t) {
    position_ = std::clamp(t, 0.0, duration_);
    update_label();
    gtk_widget_queue_draw(canvas_);
}

void Timeline::set_start(double t) {
    double min_len = std::min(0.5, duration_);
    start_ = std::clamp(t, 0.0, std::max(0.0, end_ - min_len));
    update_label();
    gtk_widget_queue_draw(canvas_);
}

void Timeline::set_end(double t) {
    double min_len = std::min(0.5, duration_);
    end_ = std::clamp(t, std::min(duration_, start_ + min_len), duration_);
    update_label();
    gtk_widget_queue_draw(canvas_);
}

void Timeline::reset_trim() {
    start_ = 0.0;
    end_ = duration_;
    update_label();
    gtk_widget_queue_draw(canvas_);
}

double Timeline::usable() const {
    return std::max(1.0, static_cast<double>(gtk_widget_get_width(canvas_)) - kHandle * 2.0);
}

double Timeline::x_of(double t) const {
    return kHandle + (duration_ > 0.0 ? t / duration_ : 0.0) * usable();
}

void Timeline::move_to(double x) {
    double u = usable();
    double t = std::clamp((x - kHandle) / u, 0.0, 1.0) * duration_;
    double half = (kHandle / 2.0 / u) * duration_;
    if (drag_mode_ == 1) {
        set_start(t + half);
        for (auto& fn : seek_cbs_) fn(start_);
    } else if (drag_mode_ == 2) {
        set_end(t - half);
        for (auto& fn : seek_cbs_) fn(end_);
    } else {
        for (auto& fn : seek_cbs_) fn(t);
    }
}

void Timeline::update_label() {
    std::string s = fmt_time(position_) + "    Start " + fmt_time(start_) +
                    "    End " + fmt_time(end_) + "    Length " + fmt_time(end_ - start_);
    gtk_label_set_text(GTK_LABEL(times_), s.c_str());
}

void Timeline::load(const std::string& video_path, double duration_s) {
    int gen = ++load_gen_;
    duration_ = std::max(0.0, duration_s);
    position_ = 0.0;
    clear_thumbs();
    reset_trim();

    if (duration_ <= 0.05 || !fs::exists(video_path)) return;

    std::thread([this, gen, video_path, dur = duration_]() {
        std::vector<GdkTexture*> loaded;
        std::string desc = "filesrc location=\"" + video_path +
                           "\" ! decodebin ! videoconvert ! videoscale ! video/x-raw,width=160,height=90 ! gdkpixbufsink name=sink sync=false";
        GstElement* pipe = gst_parse_launch(desc.c_str(), nullptr);
        if (pipe) {
            GstElement* sink = gst_bin_get_by_name(GST_BIN(pipe), "sink");
            gst_element_set_state(pipe, GST_STATE_PAUSED);
            gst_element_get_state(pipe, nullptr, nullptr, 5 * GST_SECOND);
            for (int i = 0; i < kFrames && gen == load_gen_; ++i) {
                double t = dur * (i + 0.5) / kFrames;
                gst_element_seek_simple(pipe, GST_FORMAT_TIME,
                    static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT),
                    static_cast<gint64>(t * GST_SECOND));
                gst_element_get_state(pipe, nullptr, nullptr, 2 * GST_SECOND);
                if (sink) {
                    GdkPixbuf* pb = nullptr;
                    g_object_get(sink, "last-pixbuf", &pb, nullptr);
                    if (pb) {
                        loaded.push_back(gdk_texture_new_for_pixbuf(pb));
                        g_object_unref(pb);
                    }
                }
            }
            if (sink) gst_object_unref(sink);
            gst_element_set_state(pipe, GST_STATE_NULL);
            gst_object_unref(pipe);
        }
        if (gen == load_gen_ && !loaded.empty()) {
            auto* payload = new ThumbsPayload{this, gen, std::move(loaded)};
            g_idle_add([](gpointer data) -> gboolean {
                auto* p = static_cast<ThumbsPayload*>(data);
                if (p->gen == p->self->load_gen_) {
                    p->self->clear_thumbs();
                    p->self->thumbs_ = std::move(p->thumbs);
                    gtk_widget_queue_draw(p->self->canvas_);
                } else {
                    for (GdkTexture* t : p->thumbs) g_object_unref(t);
                }
                delete p;
                return G_SOURCE_REMOVE;
            }, payload);
        } else {
            for (GdkTexture* t : loaded) g_object_unref(t);
        }
    }).detach();
}

void Timeline::snapshot(GtkSnapshot* snapshot, float width, float height) {
    if (width <= 0.0f || height <= 0.0f) return;
    float u = static_cast<float>(usable());
    float tx = kHandle;
    float ty = 3.0f;
    float th = height - 6.0f;

    graphene_rect_t rect;
    auto high = parse_rgba(palette().high);
    graphene_rect_init(&rect, tx, ty, u, th);
    gtk_snapshot_append_color(snapshot, &high, &rect);

    if (!thumbs_.empty()) {
        float cw = u / static_cast<float>(thumbs_.size());
        for (size_t i = 0; i < thumbs_.size(); ++i) {
            float cx = tx + static_cast<float>(i) * cw;
            graphene_rect_t cr;
            graphene_rect_init(&cr, cx, ty, cw + 0.5f, th);
            gtk_snapshot_push_clip(snapshot, &cr);
            gtk_snapshot_append_texture(snapshot, thumbs_[i], &cr);
            gtk_snapshot_pop(snapshot);
        }
    }

    float a = static_cast<float>(x_of(start_));
    float b = static_cast<float>(x_of(end_));
    auto dim = parse_rgba("#0E0F14", 0.67f);
    if (a > tx) {
        graphene_rect_init(&rect, tx, ty, a - tx, th);
        gtk_snapshot_append_color(snapshot, &dim, &rect);
    }
    if (b < tx + u) {
        graphene_rect_init(&rect, b, ty, (tx + u) - b, th);
        gtk_snapshot_append_color(snapshot, &dim, &rect);
    }

    auto accent = parse_rgba(palette().accent);
    auto on_accent = parse_rgba(palette().on_accent);
    auto on_surface = parse_rgba(palette().on_surface);

    float bw = std::max(0.0f, b - a);
    graphene_rect_init(&rect, a, 0.0f, bw, 3.0f);
    gtk_snapshot_append_color(snapshot, &accent, &rect);
    graphene_rect_init(&rect, a, height - 3.0f, bw, 3.0f);
    gtk_snapshot_append_color(snapshot, &accent, &rect);
    graphene_rect_init(&rect, a, 0.0f, 3.0f, height);
    gtk_snapshot_append_color(snapshot, &accent, &rect);
    graphene_rect_init(&rect, b - 3.0f, 0.0f, 3.0f, height);
    gtk_snapshot_append_color(snapshot, &accent, &rect);

    graphene_size_t r10, zero;
    graphene_size_init(&r10, 10.0f, 10.0f);
    graphene_size_init(&zero, 0.0f, 0.0f);
    GskRoundedRect rr;

    graphene_rect_init(&rect, a - kHandle, 0.0f, kHandle, height);
    gsk_rounded_rect_init(&rr, &rect, &r10, &zero, &zero, &r10);
    gtk_snapshot_push_rounded_clip(snapshot, &rr);
    gtk_snapshot_append_color(snapshot, &accent, &rect);
    gtk_snapshot_pop(snapshot);
    graphene_rect_init(&rect, a - kHandle / 2.0f - 2.0f, (height - 22.0f) / 2.0f, 4.0f, 22.0f);
    gtk_snapshot_append_color(snapshot, &on_accent, &rect);

    graphene_rect_init(&rect, b, 0.0f, kHandle, height);
    gsk_rounded_rect_init(&rr, &rect, &zero, &r10, &r10, &zero);
    gtk_snapshot_push_rounded_clip(snapshot, &rr);
    gtk_snapshot_append_color(snapshot, &accent, &rect);
    gtk_snapshot_pop(snapshot);
    graphene_rect_init(&rect, b + kHandle / 2.0f - 2.0f, (height - 22.0f) / 2.0f, 4.0f, 22.0f);
    gtk_snapshot_append_color(snapshot, &on_accent, &rect);

    float px = static_cast<float>(x_of(position_));
    graphene_rect_init(&rect, px - 1.0f, 0.0f, 2.0f, height);
    gtk_snapshot_append_color(snapshot, &on_surface, &rect);
}

} // namespace snip
