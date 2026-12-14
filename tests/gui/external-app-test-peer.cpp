// SPDX-License-Identifier: GPL-3.0-or-later
#include <gio/gio.h>

namespace {

void writeReceipt(const char *name, const char *text)
{
    auto *path = g_build_filename(g_getenv("NANOSCAN_TEST_HANDOFF_DIR"), name, nullptr);
    g_file_set_contents(path, text, -1, nullptr);
    g_free(path);
}

} // namespace

int main(int argc, char **argv)
{
    auto *app = g_application_new("org.nanotank.ScanHandoffFixture", G_APPLICATION_HANDLES_OPEN);
    g_signal_connect(app, "startup", G_CALLBACK(+[](GApplication *application, gpointer) {
        g_application_hold(application);
    }), nullptr);
    g_signal_connect(app, "activate", G_CALLBACK(+[](GApplication *, gpointer) {
        writeReceipt("ready", "ready");
    }), nullptr);
    g_signal_connect(app, "open", G_CALLBACK(+[](GApplication *, GFile **files, gint count, const gchar *, gpointer) {
        if (count != 1)
            return;
        // A running app may read the file after its Open method has returned.
        g_timeout_add_full(G_PRIORITY_DEFAULT, 200, [](gpointer data) -> gboolean {
            auto *path = static_cast<const char *>(data);
            if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
                writeReceipt("received", path);
            return G_SOURCE_REMOVE;
        }, g_file_get_path(files[0]), g_free);
    }), nullptr);
    const int result = g_application_run(app, argc, argv);
    g_object_unref(app);
    return result;
}
