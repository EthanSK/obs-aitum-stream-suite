#!/usr/bin/env python3
"""Compile the actual recovery loop with isolated OBS/Qt stubs; never launch OBS."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] / "src/aitum-stream-suite.cpp").read_text()
result_type = "struct MacOSScreenCaptureRestartResult {" + source.split(
    "struct MacOSScreenCaptureRestartResult {", 1
)[1].split("struct MacOSCameraSourceRefreshResult", 1)[0]
function = "static void restart_macos_screen_captures()" + source.split(
    "static void restart_macos_screen_captures()", 1
)[1].split("static void refresh_macos_camera_sources()", 1)[0]
fixture = r'''
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
struct QString {
    std::string value;
    static QString fromUtf8(const char *value) { return {value}; }
    QString arg(size_t number) const {
        auto copy = *this;
        auto at = copy.value.find('%');
        assert(at != std::string::npos);
        copy.value.replace(at, 2, std::to_string(number));
        return copy;
    }
};
struct obs_property_t { bool enabled, callback_result, recovered; int attempts = 0; };
struct obs_properties_t { obs_property_t *button; };
struct obs_source_t { const char *id, *name; obs_properties_t *properties; int refs = 0; };
bool inside_enumeration;
obs_source_t *obs_source_get_ref(obs_source_t *source) { source->refs++; return source; }
struct OBSSourceAutoRelease {
    obs_source_t *source;
    explicit OBSSourceAutoRelease(obs_source_t *value) : source(value) {}
    OBSSourceAutoRelease(const OBSSourceAutoRelease &) = delete;
    OBSSourceAutoRelease(OBSSourceAutoRelease &&other) : source(other.source) { other.source = nullptr; }
    ~OBSSourceAutoRelease() { if (source) { assert(source->refs > 0); source->refs--; } }
    operator obs_source_t *() const { return source; }
};
const char *obs_source_get_id(obs_source_t *source) { return source->id; }
const char *obs_source_get_name(obs_source_t *source) { return source->name; }
obs_properties_t *obs_source_properties(obs_source_t *source) {
    assert(!inside_enumeration && source->refs > 0); return source->properties;
}
obs_property_t *obs_properties_get(obs_properties_t *props, const char *name) {
    assert(strcmp(name, "reactivate_capture") == 0); return props->button;
}
bool obs_property_enabled(obs_property_t *button) { return button->enabled; }
bool obs_property_button_clicked(obs_property_t *button, obs_source_t *) {
    assert(!inside_enumeration);
    button->attempts++; button->enabled = !button->recovered; return button->callback_result;
}
int destroyed_properties;
void obs_properties_destroy(obs_properties_t *) { destroyed_properties++; }
std::vector<obs_source_t *> sources;
void obs_enum_sources(bool (*callback)(void *, obs_source_t *), void *data) {
    inside_enumeration = true;
    for (auto *source : sources) if (!callback(data, source)) break;
    inside_enumeration = false;
}
const char *obs_module_text(const char *key) {
    if (strcmp(key, "RestartScreenCaptureResult") == 0) return "Restarted %1 of %2";
    return key;
}
struct QStatusBar {
    std::string message;
    void showMessage(const QString &text, int timeout) { assert(timeout == 5000); message = text.value; }
} status_bar;
struct QMainWindow { QStatusBar *statusBar() { return &status_bar; } } main_window;
void *obs_frontend_get_main_window() { return &main_window; }
constexpr int LOG_INFO = 200, LOG_WARNING = 300;
std::vector<std::string> logs;
void blog(int, const char *format, ...) {
    char text[1024]; va_list args; va_start(args, format);
    vsnprintf(text, sizeof(text), format, args); va_end(args); logs.emplace_back(text);
}
'''
fixture += result_type + function
fixture += r'''
int main() {
    obs_property_t healthy{false, true, true}, failed{true, true, false}, audio{true, true, true};
    obs_properties_t hp{&healthy}, fp{&failed}, ap{&audio};
    obs_source_t camera{"macos-avcapture", "camera", &fp};
    obs_source_t video{"screen_capture", "screen", &hp};
    obs_source_t broken{"screen_capture", "broken", &fp};
    obs_source_t sound{"sck_audio_capture", "desktop audio", &ap};
    obs_source_t no_properties{"screen_capture", "missing properties", nullptr};
    sources = {&camera}; restart_macos_screen_captures();
    assert(status_bar.message == "RestartScreenCaptureNoneFound" && failed.attempts == 0);
    sources = {&video, &no_properties}; restart_macos_screen_captures();
    assert(status_bar.message == "RestartScreenCaptureNoneRestartable" && healthy.attempts == 0);
    puts("PASS: healthy captures and unrelated camera sources are left untouched");
    sources = {&broken}; logs.clear(); restart_macos_screen_captures();
    assert(status_bar.message == "Restarted 0 of 1" && failed.enabled && failed.attempts == 1);
    assert(logs[0].find("result=retry-failed") != std::string::npos);
    puts("PASS: a properties-refresh return value cannot report a failed restart as successful");
    sources = {&broken, &sound}; restart_macos_screen_captures();
    assert(status_bar.message == "Restarted 1 of 2" && failed.attempts == 2 && audio.attempts == 1);
    assert(!audio.enabled && failed.enabled);
    assert(destroyed_properties == 4);
    for (auto *source : sources) assert(source->refs == 0);
    puts("PASS: audio-only ScreenCaptureKit recovery is included and failures remain retryable");
    puts("PASS: inventory and recovery run outside source enumeration, with balanced retained sources");
}
'''

with tempfile.TemporaryDirectory(prefix="aitum-restart-test-") as directory:
    harness = Path(directory) / "restart.cpp"
    binary = Path(directory) / "restart"
    harness.write_text(fixture)
    subprocess.run(["xcrun", "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    str(harness), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
