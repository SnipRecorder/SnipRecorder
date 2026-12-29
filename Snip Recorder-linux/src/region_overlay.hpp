#pragma once

#include "monitors.hpp"

#include <functional>
#include <optional>
#include <string>

namespace snip {

struct SnipResult {
    Rect area;              // selected region in captured image pixels
    int source_w = 0;       // full captured screen width (for videocrop on Wayland)
    int source_h = 0;       // full captured screen height (for videocrop on Wayland)
    bool all_screens = false;
    std::string image_path; // cropped PNG temp file
};

void select_region_async(std::function<void(std::optional<SnipResult>)> callback);

} // namespace snip
