#pragma once

#include "monitors.hpp"

#include <gtk/gtk.h>

namespace snip {

// Shows a dashed accent border around the active recording region.
class RecordingFrame {
public:
    ~RecordingFrame();
    void show(const Rect& area, int source_w, int source_h);
    void hide();

private:
    GtkWidget* window_ = nullptr;
};

} // namespace snip
