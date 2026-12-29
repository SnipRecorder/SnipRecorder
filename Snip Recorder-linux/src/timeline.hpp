#pragma once

#include <gtk/gtk.h>

#include <functional>
#include <string>
#include <vector>

namespace snip {

class Timeline {
public:
    Timeline();
    ~Timeline();

    GtkWidget* widget() const { return root_; }
    void on_seek(std::function<void(double)> fn);

    double start() const { return start_; }
    double end() const { return end_; }
    double position() const { return position_; }
    void set_position(double t);

    void set_start(double t);
    void set_end(double t);
    void reset_trim();
    void load(const std::string& video_path, double duration_s);

    // Used by internal canvas widget
    void snapshot(GtkSnapshot* snapshot, float width, float height);

private:
    GtkWidget* root_ = nullptr;
    GtkWidget* canvas_ = nullptr;
    GtkWidget* times_ = nullptr;
    double duration_ = 0.0;
    double position_ = 0.0;
    double start_ = 0.0;
    double end_ = 0.0;
    int drag_mode_ = 0; // 0 none, 1 start, 2 end, 3 playhead
    double drag_start_x_ = 0.0;
    int load_gen_ = 0;
    std::vector<GdkTexture*> thumbs_;
    std::vector<std::function<void(double)>> seek_cbs_;

    double usable() const;
    double x_of(double t) const;
    void move_to(double x);
    void update_label();
    void clear_thumbs();
};

} // namespace snip
