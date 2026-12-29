#include "window.hpp"

#include <gst/gst.h>
#include <gtk/gtk.h>

#include <memory>

namespace {

std::unique_ptr<snip::MainWindow> g_window;

void on_activate(GtkApplication* app, gpointer) {
    if (!g_window) {
        g_window = std::make_unique<snip::MainWindow>(app);
    }
    g_window->present();
}

int on_command_line(GtkApplication* app, GApplicationCommandLine* cmd, gpointer) {
    GVariantDict* opts = g_application_command_line_get_options_dict(cmd);
    g_application_activate(G_APPLICATION(app));
    if (g_variant_dict_contains(opts, "toggle") && g_window) {
        g_window->toggle_hotkey();
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    gst_init(&argc, &argv);

    GtkApplication* app = gtk_application_new(
        SNIP_APP_ID,
        static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_COMMAND_LINE));

    const GOptionEntry entries[] = {
        {"toggle", 't', 0, G_OPTION_ARG_NONE, nullptr,
         "Start a new snip or stop the active recording", nullptr},
        {nullptr, 0, 0, G_OPTION_ARG_NONE, nullptr, nullptr, nullptr},
    };
    g_application_add_main_option_entries(G_APPLICATION(app), entries);

    g_signal_connect(app, "activate", G_CALLBACK(on_activate), nullptr);
    g_signal_connect(app, "command-line", G_CALLBACK(on_command_line), nullptr);

    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_window.reset();
    g_object_unref(app);
    return status;
}
