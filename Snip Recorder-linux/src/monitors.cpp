#include "monitors.hpp"

#include <gdk/gdk.h>

#include <algorithm>
#include <cstring>
#include <sstream>

namespace snip {

bool is_wayland() {
    GdkDisplay* display = gdk_display_get_default();
    if (!display) return false;
    const char* name = G_OBJECT_TYPE_NAME(display);
    if (!name) return false;
    return std::strstr(name, "Wayland") != nullptr || std::strstr(name, "wayland") != nullptr;
}

std::vector<MonitorInfo> all_monitors() {
    std::vector<MonitorInfo> result;
    GdkDisplay* display = gdk_display_get_default();
    if (display) {
        GListModel* model = gdk_display_get_monitors(display);
        guint n = g_list_model_get_n_items(model);
        for (guint i = 0; i < n; ++i) {
            auto* m = GDK_MONITOR(g_list_model_get_item(model, i));
            if (!m) continue;
            GdkRectangle geom{};
            gdk_monitor_get_geometry(m, &geom);
            int scale = std::max(1, gdk_monitor_get_scale_factor(m));
            const char* conn = gdk_monitor_get_connector(m);
            const char* desc = gdk_monitor_get_description(m);
            MonitorInfo info;
            info.connector = conn ? conn : ("monitor-" + std::to_string(i));
            info.name = desc ? desc : info.connector;
            info.bounds = {geom.x, geom.y, geom.width, geom.height};
            info.scale = scale;
            result.push_back(std::move(info));
            g_object_unref(m);
        }
    }
    if (result.empty()) {
        result.push_back({"Primary", "default", {0, 0, 1920, 1080}, 1});
    }
    std::sort(result.begin(), result.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        if (a.bounds.x != b.bounds.x) return a.bounds.x < b.bounds.x;
        return a.bounds.y < b.bounds.y;
    });
    return result;
}

Rect desktop_bounds() {
    auto mons = all_monitors();
    int x0 = mons[0].bounds.x;
    int y0 = mons[0].bounds.y;
    int x1 = x0 + mons[0].bounds.w;
    int y1 = y0 + mons[0].bounds.h;
    for (const auto& m : mons) {
        x0 = std::min(x0, m.bounds.x);
        y0 = std::min(y0, m.bounds.y);
        x1 = std::max(x1, m.bounds.x + m.bounds.w);
        y1 = std::max(y1, m.bounds.y + m.bounds.h);
    }
    return {x0, y0, x1 - x0, y1 - y0};
}

std::string monitors_summary() {
    auto mons = all_monitors();
    std::ostringstream oss;
    oss << "Screens: ";
    for (size_t i = 0; i < mons.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << (mons[i].bounds.w * mons[i].scale) << "×" << (mons[i].bounds.h * mons[i].scale);
    }
    return oss.str();
}

} // namespace snip
