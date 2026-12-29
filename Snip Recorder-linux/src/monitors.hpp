#pragma once

#include <string>
#include <vector>

namespace snip {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    bool contains(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

struct MonitorInfo {
    std::string name;
    std::string connector;
    Rect bounds;
    int scale = 1;
};

bool is_wayland();
std::vector<MonitorInfo> all_monitors();
Rect desktop_bounds();
std::string monitors_summary();

} // namespace snip
