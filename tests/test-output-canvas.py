#!/usr/bin/env python3
"""Run test-output-canvas.py with the OBS, framework, dependency and Qt paths
to check canvas recovery offscreen without network outputs. — GPT-6.3 Astra
"""
import argparse
import configparser
import json
import os
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--obs-source", type=Path, required=True)
parser.add_argument("--frameworks", type=Path, required=True)
parser.add_argument("--obs-deps", type=Path, required=True)
parser.add_argument("--qt-prefix", type=Path, required=True)
parser.add_argument("--preview", type=Path)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
obs = args.obs_source.resolve()
frameworks = args.frameworks.resolve()
qt = args.qt_prefix.resolve()
canvas = (root / "src/docks/canvas-dock.cpp").read_text()
row = (root / "src/utils/widgets/output-widget.cpp").read_text()
text = configparser.ConfigParser(interpolation=None, strict=False)
text.optionxform = str
text.read_string("[labels]\n" + (root / "data/locale/en-US.ini").read_text(encoding="utf-8-sig"))


def section(source, first, last):
    start = source.index(first)
    return source[start:source.index(last, start)]


# Compile the actual recovery, encoder binding, start wrapper and feedback code.
# Substitute only the host window and output transport. — GPT-6.3 Astra
cpp = r'''
#include <obs.hpp>
#include <util/config-file.h>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtGui/QPixmap>
#include <cassert>
#include <list>
#include <cstring>
#include <cstdio>
#include <string>
const char *obs_module_text(const char *key) {
'''
for name in ("OutputCanvasBusy", "OutputCanvasReady", "OutputCanvasUnavailable", "CanvasNotFound", "OutputStartFailed",
             "OutputStoppedUnexpectedly", "OutputEncoderFailed", "OutputRejected", "OutputConnectionFailed",
             "OutputDisconnected", "OutputDiskFull", "NoVideoEncoder", "NoAudioEncoder"):
    cpp += f'    if (!strcmp(key, "{name}")) return {json.dumps(text["labels"][name].strip(chr(34)))};\n'
cpp += r'''
    return key;
}
struct CanvasDock {
    obs_canvas_t *canvas;
    bool settings = true, videoPending = false;
    uint32_t canvas_width = 1670, canvas_height = 1080;
    bool EnsureVideo();
    bool VideoReady() const;
    static void PreparePendingVideo();
    static bool EnsureOutputVideo(obs_canvas_t *, bool checkOnly = false);
};
std::list<CanvasDock *> canvas_docks;
'''
cpp += section(canvas, "bool CanvasDock::EnsureVideo()", "void CanvasDock::reset_live_state()")
cpp += section(row, "#ifdef __APPLE__", "OutputWidget::OutputWidget(")
cpp += r'''
obs_output_t *obs_frontend_get_recording_output() { return nullptr; }
obs_output_t *obs_frontend_get_replay_buffer_output() { return nullptr; }
obs_output_t *obs_frontend_get_streaming_output() { return nullptr; }
config_t *obs_frontend_get_user_config() { return nullptr; }
const char *obs_frontend_get_locale_string(const char *key) { return key; }
struct OutputWidget : QWidget {
    QLabel *outputError = nullptr;
    QByteArray waitingCanvas;
    void CheckCanvasRecovery();
    QPushButton *outputButton = new QPushButton("Start");
    bool starting = false, stopping = false, failNow = false;
    int starts = 0;
    obs_output_t *output = nullptr;
    OBSDataAutoRelease settings = obs_data_create();
    OBSEncoderAutoRelease bound;
    static bool EncoderAvailable(const char *) { return false; }
    void ShowOutputError(const QString &message);
    void ShowStopError(int);
    bool StartOutput(bool automated = true);
    obs_encoder_t *GetVideoEncoder(obs_data_t *, bool, bool, const char *, bool);
    bool StartConfiguredOutput(bool automated) {
        bound = GetVideoEncoder(settings, true, false, "Twitch", automated);
        if (!bound) return false;
        ++starts;
        return !failNow;
    }
    OutputWidget() {
        obs_data_set_bool(settings, "enabled", true);
        obs_data_set_string(settings, "type", "stream");
        obs_data_set_string(settings, "canvas", "Platform 1080p");
        obs_data_set_string(settings, "video_encoder", "com.apple.videotoolbox.videoencoder.ave.avc");
        auto outputLayout = new QHBoxLayout;
        outputLayout->addWidget(new QLabel("Twitch Output"));
        outputLayout->addWidget(new QLabel("Platform 1080p"));
        outputLayout->addWidget(outputButton);
        outputButton->setCheckable(true);
        connect(outputButton, &QPushButton::clicked, [this] {
            if (!StartOutput()) outputButton->setChecked(false);
        });
'''
cpp += section(row, "auto rows = new QVBoxLayout(this);", "std::string startName = ")
cpp += "    }\n};\n"
cpp += section(row, "void OutputWidget::ShowOutputError(", "bool OutputWidget::StartConfiguredOutput(")
cpp += section(row, "void OutputWidget::CheckCanvasRecovery()", "void OutputWidget::CheckActive()")
cpp += section(row, "obs_encoder_t *OutputWidget::GetVideoEncoder(", "bool OutputWidget::EncoderAvailable(")
cpp += r'''
void frame(void *, video_data *) {}
int main(int argc, char **argv) {
    QApplication app(argc,argv);
    assert(obs_startup("en-US", nullptr, nullptr));
    obs_audio_info audio{48000, SPEAKERS_STEREO};
    assert(obs_reset_audio(&audio));
    obs_video_info video{};
    video.graphics_module = argv[1];
    video.fps_num = 30;
    video.fps_den = 1;
    video.base_width = video.output_width = 320;
    video.base_height = video.output_height = 180;
    video.output_format = VIDEO_FORMAT_NV12;
    video.colorspace = VIDEO_CS_709;
    video.range = VIDEO_RANGE_PARTIAL;
    video.gpu_conversion = true;
    assert(obs_reset_video(&video) == OBS_VIDEO_SUCCESS);
    obs_encoder_info info{};
    info.id = "com.apple.videotoolbox.videoencoder.ave.avc";
    info.type = OBS_ENCODER_VIDEO;
    info.codec = "h264";
    info.get_name = [](void *) { return "fixture"; };
    info.create = [](obs_data_t *, obs_encoder_t *e) -> void * { return e; };
    info.destroy = [](void *) {};
    info.encode = [](void *, encoder_frame *, encoder_packet *, bool *) { return false; };
    obs_register_encoder(&info);
    {
        OBSCanvasAutoRelease c = obs_canvas_create("Platform 1080p", nullptr, PROGRAM);
        CanvasDock dock{c};
        canvas_docks.push_back(&dock);
        auto mainVideo = obs_get_video();
        obs_add_raw_video_callback(nullptr, frame, nullptr);
        assert(obs_video_active());
        // On OBS 33 the old setup call initialized the idle canvas, invalidating the missing-video test. Found and fixed by GPT-6.3 Astra.
        if (obs_get_version() < MAKE_SEMANTIC_VERSION(33, 0, 0))
            assert(!obs_canvas_reset_video(c, &video));
        assert(!obs_canvas_get_video(c));
        assert(!dock.EnsureVideo() && dock.videoPending);
        OutputWidget row;
        row.resize(280, 120);
        row.show();
        for (int i=0; i<4; ++i) {
            row.outputButton->click();
            CanvasDock::PreparePendingVideo();
            assert(!row.outputButton->isChecked() && row.outputButton->isEnabled());
            assert(row.outputError->isVisible() && row.outputError->text().contains("Platform 1080p"));
            assert(row.outputError->text() == row.outputButton->accessibleDescription());
            assert(row.starts == 0 && !row.bound && !obs_canvas_get_video(c));
            assert(obs_video_active() && obs_get_video() == mainVideo);
        }
        app.processEvents();
        if (argc>2) assert(row.grab().save(argv[2]));
        puts("PASS: four failed clicks give persistent feedback while the main video continues");
        obs_remove_raw_video_callback(frame, nullptr);
        assert(!obs_video_active());
        CanvasDock::PreparePendingVideo();
        video_t *extra = obs_canvas_get_video(c);
        assert(extra && !dock.videoPending && extra != mainVideo);
        assert(video_output_get_width(extra)==1670 && video_output_get_height(extra)==1080);
        row.CheckCanvasRecovery();
        assert(row.starts==0 && row.outputError->text().contains("Video restored"));
        assert(row.waitingCanvas.isEmpty() && !row.outputButton->isChecked());
        obs_add_raw_video_callback(nullptr, frame, nullptr);
        assert(obs_video_active());
        row.outputButton->click();
        assert(row.starts==1 && row.bound && row.outputError->isHidden());
        assert(obs_encoder_video(row.bound)==extra && obs_get_video()==mainVideo);
        assert(obs_encoder_get_width(row.bound)==1672 && obs_encoder_get_height(row.bound)==1080);
        assert(obs_canvas_get_video(c)==extra && obs_video_active());
        puts("PASS: idle recovery, then second stream binds 1672x1080 video while main stays active");
        row.failNow = true;
        assert(!row.StartOutput() && row.outputError->isVisible());
        row.ShowStopError(OBS_OUTPUT_CONNECT_FAILED);
        assert(row.outputError->text().contains("connect"));
        row.ShowStopError(OBS_OUTPUT_INVALID_STREAM);
        assert(row.outputError->text().contains("rejected"));
        row.ShowStopError(OBS_OUTPUT_ENCODE_ERROR);
        assert(row.outputError->text().contains("encoder"));
        row.failNow = false;
        assert(row.StartOutput() && row.outputError->isHidden());
        row.ShowStopError(OBS_OUTPUT_SUCCESS);
        assert(row.outputError->isHidden());
        obs_data_set_string(row.settings,"canvas","missing");
        assert(!row.StartOutput() && row.outputError->isVisible() && !row.bound);
        dock.canvas_width = 1280;
        assert(!dock.EnsureVideo() && obs_canvas_get_video(c)==extra);
        dock.canvas_width = 1670;
        assert(dock.EnsureVideo() && !dock.videoPending);
        obs_remove_raw_video_callback(frame, nullptr);
        canvas_docks.clear();
        OBSCanvasAutoRelease fresh = obs_canvas_create("Second", nullptr, PROGRAM);
        CanvasDock next{fresh};
        canvas_docks.push_back(&next);
        assert(CanvasDock::EnsureOutputVideo(fresh));
        assert(obs_canvas_get_video(fresh));
        canvas_docks.clear();
        obs_canvas_remove(fresh);
        obs_canvas_remove(c);
        puts("PASS: error categories, recovery, no fallback and no live resize");
    }
    obs_shutdown();
}
'''
with tempfile.TemporaryDirectory(prefix="aitum-canvas-test-") as temp:
    work = Path(temp)
    source = work / "canvas.cpp"
    source.write_text(cpp)
    subprocess.run(["xcrun", "clang++", "-std=c++17", "-I", obs / "libobs", "-I", obs / "build_macos/config",
                    "-I", args.obs_deps.resolve() / "include", "-F", qt / "lib", "-F", frameworks,
                    "-framework", "QtCore", "-framework", "QtGui", "-framework", "QtWidgets",
                    "-framework", "libobs", "-Wl,-rpath," + str(frameworks), "-Wl,-rpath," + str(qt / "lib"),
                    source, "-o", work / "test"], check=True)
    argv = [work / "test", frameworks / "libobs-opengl.dylib"]
    if args.preview:
        argv.append(args.preview.resolve())
    subprocess.run(argv, check=True, cwd=work, timeout=25, env={
        **os.environ, "HOME": str(work), "QT_QPA_PLATFORM": "offscreen",
        "QT_QPA_PLATFORM_PLUGIN_PATH": str(qt / "plugins/platforms")})
