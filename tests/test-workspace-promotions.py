#!/usr/bin/env python3
"""Run with the same four SDK paths as test-output-canvas.py to exercise
the production feed, tabs and saved selection offline. — GPT-6.3 Astra
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
for key in ("obs-source", "frameworks", "obs-deps", "qt-prefix"):
    parser.add_argument("--" + key, type=Path, required=True)
args = parser.parse_args()
qt = args.qt_prefix.resolve()
obs = args.obs_source.resolve()
frameworks = args.frameworks.resolve()
source = (Path(__file__).resolve().parents[1] / "src/aitum-stream-suite.cpp").read_text()


def section(start, stop):
    first = source.index(start)
    return source[first:source.index(stop, first)]


for removed in ('"partnerBlocks"', '"extensions"', 'reset_extensions_dock_state', 'partnerBlockActions'):
    if removed in source:
        raise AssertionError("Promotional path present: " + removed)

cpp = r'''
#include <obs-data.h>
#include <QtCore/QThread>
#include <cstring>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMainWindow>
#include <QtWidgets/QToolBar>
#include <QtWidgets/QTabBar>
#include <cassert>
#include <thread>
#include <tuple>
#include <vector>

QMainWindow *window;
QToolBar *toolbar;
QTabBar *modesTabBar;
void reset_live_dock_state() {}
void reset_build_dock_state() {}
void reset_overlays_dock_state() {}
QIcon generateEmojiQIcon(QString, QColor) { return {}; }
const char *obs_module_text(const char *key) { return key; }
void *obs_frontend_get_main_window() { return window; }
struct file_download_data { struct { const char *array; size_t num; } buffer; };
void *plugin_metadata_download_info = nullptr;
void download_info_destroy(void *) {}
QStringList urls, ids;
struct BrowserDock : QWidget {
    BrowserDock(const char *, const char *url, QWidget *w) : QWidget(w) {
        assert(QThread::currentThread() == w->thread());
        urls << url;
    }
};
void obs_frontend_add_dock_by_id(const char *id, const char *, BrowserDock *) { ids << id; }
'''
cpp += section("bool plugin_metadata_downloaded(", "void transition_start(")
cpp += section("std::vector<std::tuple<std::string, void (*)(void), QString, bool>> fixed_tabs",
               "static bool scene_collection_changing")
cpp += section("static int saved_dock_mode_index(", "void load_current_profile_config()")
cpp += r'''
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QMainWindow host;
    window = &host;
    toolbar = host.addToolBar("Aitum");
    modesTabBar = new QTabBar();
'''
cpp += section("for (auto it : fixed_tabs) {", "auto addModeAction =")
cpp += r'''
    auto &tabs = *modesTabBar;
    assert(tabs.count() == 3 && tabs.tabText(0) == "Live" && tabs.tabText(1) == "Build");
    assert(tabs.tabText(2) == "Overlays" && !tabs.isTabVisible(2));
    int custom = tabs.addTab("Producer");
    tabs.setCurrentIndex(1);
    const auto actions = toolbar->actions();
    auto feed = [&](const char *json) {
        file_download_data f{{json, strlen(json)}};
        std::thread worker([&] { assert(plugin_metadata_downloaded(nullptr, &f)); });
        worker.join();
        app.processEvents();
        assert(toolbar->actions() == actions && tabs.count() == 4);
        assert(tabs.currentIndex() == 1 && tabs.tabText(custom) == "Producer");
    };
    feed("");
    feed("{}");
    feed(R"({"data":{"partnerBlocks":[{"text":"Shop"}],"extensions":[{"name":"Shop","url":"https://shop.invalid"}]}})");
    assert(urls.empty() && ids.empty() && !tabs.isTabVisible(2));
    feed(R"({"data":{"show_overlays":true,"partnerBlocks":[{}],"extensions":[{"name":"Other","url":"https://other.invalid"}]}})");
    assert(tabs.isTabVisible(2));
    assert(urls == QStringList({"https://chat.aitumsuite.tv/overlays", "https://chat.aitumsuite.tv/select"}));
    assert(ids == QStringList({"AitumStreamSuiteOverlays", "AitumStreamSuiteSelect"}));
    puts("PASS: no partner actions or storefronts, only the two built-in overlay URLs when enabled");

    auto select = [&](const char *json) {
        auto config = obs_data_create_from_json(json);
        auto dsm = obs_data_item_byname(config, "dock_state_mode");
        QString modesTab;
'''
cpp += section("const auto saved_index = saved_dock_mode_index(dsm);", "load_canvas(first_create);")
cpp += r'''
        obs_data_release(config);
        return tabs.currentIndex();
    };
    assert(select(R"({"dock_state_mode":"Extensions"})") == 0);
    assert(select(R"({"dock_state_mode":"Build"})") == 1);
    assert(select(R"({"dock_state_mode":"Producer"})") == custom);
    assert(select(R"({"dock_state_mode":"Overlays"})") == 2);
    assert(select(R"({"dock_state_mode":3})") == 0);
    assert(select(R"({"dock_state_mode":1})") == 1);
    assert(select(R"({"dock_state_mode":99999999999})") == 1);
    assert(select("{}") == 0);
    tabs.moveTab(0, 1);
    tabs.setCurrentIndex(0);
    assert(select(R"({"dock_state_mode":"Extensions"})") == 1);
    int own = tabs.addTab("Extensions");
    assert(select(R"({"dock_state_mode":"Extensions"})") == own);
    assert(urls.size() == 2);
    puts("PASS: profile changes restore Live, reordered tabs and named user layouts survive");
}
'''
with tempfile.TemporaryDirectory(prefix="aitum-tabs-") as tmp:
    work = Path(tmp)
    path = work / "tabs.cpp"
    path.write_text(cpp)
    subprocess.run(["xcrun", "clang++", "-std=c++17", "-I", obs / "libobs", "-I", obs / "build_macos/config",
                    "-I", args.obs_deps.resolve() / "include", "-F", qt / "lib", "-F", frameworks,
                    "-framework", "QtCore", "-framework", "QtGui", "-framework", "QtWidgets",
                    "-framework", "libobs", "-Wl,-rpath," + str(frameworks), "-Wl,-rpath," + str(qt / "lib"),
                    path, "-o", work / "test"], check=True)
    subprocess.run([work / "test"], cwd=work, check=True, timeout=15, env={
        **os.environ, "HOME": str(work), "QT_QPA_PLATFORM": "offscreen",
        "QT_PLUGIN_PATH": str(qt / "plugins")})
