#!/usr/bin/env python3
"""Exercise the Outputs toolbar in Qt offscreen, with no OBS process or service calls."""
import argparse
import configparser
import json
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("--qt-prefix", type=Path, required=True)
parser.add_argument("--preview", type=Path, help="Save an offscreen toolbar image")
args = parser.parse_args()
qt = args.qt_prefix.resolve()
source = (root / "src/docks/output-dock.cpp").read_text()
labels = configparser.ConfigParser(interpolation=None, strict=False)
labels.read_string("[labels]\n" + (root / "data/locale/en-US.ini").read_text(encoding="utf-8-sig"))


def section(first, last):
    start = source.index(first)
    return source[start:source.index(last, start)]


# Compile the production toolbar and its menu/state transitions. Replace the
# output boundary with a recorder so no click can actually go live. — GPT-6.3 Astra
fixture = r'''
#if defined(__aarch64__)
#include <arm_acle.h>
#endif
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QStyle>
#include <QtWidgets/QToolBar>
#include <QtWidgets/QToolButton>
#include <QtGui/QMouseEvent>
#include <QtCore/QTimer>
#include <QtCore/QResource>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
const char *obs_module_text(const char *key) {
'''
for key in ("StartAllOutputs", "StartAllStreams", "StartAllRecordings", "StartingOutputs", "StopAllOutputs"):
    fixture += f'    if (!strcmp(key, "{key}")) return {json.dumps(labels["labels"][key].strip(chr(34)))};\n'
fixture += r'''
    return key;
}
struct OutputWidget {
    bool stream;
    bool IsStream() const { return stream; }
    bool IsRecord() const { return !stream; }
};
struct OutputDock : QWidget {
    QToolBar *toolbar = new QToolBar(this);
    QToolButton *startAllButton = nullptr, *stopAllButton = nullptr;
    QAction *startAllAction = nullptr, *stopAllAction = nullptr;
    QMenu *startMenu = nullptr;
    bool mainStreamEnabled = true, mainRecordEnabled = true, outputsStarting = false;
    std::vector<OutputWidget *> outputWidgets;
    std::vector<int> calls;
    void StartAll(bool streams, bool recordings) {
        calls.push_back(streams + 2 * recordings);
        SetOutputsStarting(true);
    }
    void StopAll(bool, bool) { calls.push_back(-1); }
    void UpdateStartMenu();
    void SetOutputsStarting(bool);
    OutputDock() {
        toolbar->addAction(style()->standardIcon(QStyle::SP_FileDialogDetailedView), "Settings");
        toolbar->addAction(style()->standardIcon(QStyle::SP_FileDialogNewFolder), "Add");
'''
fixture += section("startAllAction = toolbar->addAction(", "a = addMenu->addAction(")
fixture += "    }\n};\n"
fixture += section("void OutputDock::UpdateStartMenu()", "void OutputDock::SetOutputsStopping(")
fixture += r'''
void click(QWidget *w, QPoint where) {
    for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, where, w->mapToGlobal(where), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(w, &event);
    }
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    assert(QResource::registerResource("aitum.rcc"));
    assert(QResource::registerResource("obs.rcc"));
    OutputDock dock;
    auto button = dock.startAllButton;
    auto menu = dock.startMenu;
    auto toolbar = dock.toolbar;
    toolbar->setIconSize({16,16});
    dock.resize(276, 34);
    toolbar->setStyleSheet("QToolBar { spacing: 0; padding: 1px; } QToolButton { "
                          "margin: 1px; padding: 5px; max-width: 16px; max-height: 16px; }");
    toolbar->resize(dock.size());
    dock.show();
    app.processEvents();
    if (argc > 1) assert(toolbar->grab().save(argv[1]));
    assert(dock.stopAllButton->isVisible());
    const auto stopLeft = dock.stopAllButton->x();
    assert(button->width() >= button->fontMetrics().horizontalAdvance(button->text()) + button->iconSize().width() + 12);
    assert(button->isVisible() && button->text() == "Start All Outputs");
    assert(button->defaultAction() == dock.startAllAction);
    assert(button->menu() == menu && menu->actions().size() == 2);
    assert(menu->actions()[0]->text() == "Start All Streams");
    assert(menu->actions()[1]->text() == "Start All Recordings");
    int openings = 0;
    QObject::connect(menu, &QMenu::aboutToShow, [&]{ ++openings; });
    auto mainClick = [&] { click(button, button->rect().center()); };
    mainClick();
    assert(dock.calls == std::vector<int>{0} && openings == 0);
    assert(!button->isEnabled() && button->text() == "Starting...");
    app.processEvents();
    assert(dock.stopAllButton->isVisible() && dock.stopAllButton->x() == stopLeft);
    mainClick();
    assert(dock.calls.size() == 1);
    dock.SetOutputsStarting(false);
    assert(button->isEnabled() && button->text() == "Start All Outputs");
    for (int choice : {-1, 0, 1}) {
        auto before = dock.calls.size();
        bool opened = false;
        QTimer::singleShot(0, menu, [&, choice] {
            assert(menu->isVisible() && dock.calls.size() == before);
            opened = true;
            if (choice < 0) menu->close();
            else click(menu, menu->actionGeometry(menu->actions()[choice]).center());
        });
        click(button, {button->width() - 5, button->height() / 2});
        app.processEvents();
        assert(opened && !menu->isVisible());
        assert(dock.calls.size() == before + (choice >= 0));
        if (choice >= 0) assert(dock.calls.back() == choice + 1);
        dock.SetOutputsStarting(false);
    }
    assert(openings == 3);
    mainClick();
    assert(dock.calls.back() == 0 && openings == 3);
    dock.SetOutputsStarting(false);
    dock.mainStreamEnabled = dock.mainRecordEnabled = false;
    dock.UpdateStartMenu();
    assert(!button->menu());
    mainClick();
    assert(dock.calls.back() == 0 && openings == 3);
    dock.SetOutputsStarting(false);
    OutputWidget stream{true}, record{false};
    dock.outputWidgets = {&record};
    dock.UpdateStartMenu();
    assert(button->menu() == menu && menu->actions().size() == 1);
    assert(menu->actions().first()->text() == "Start All Recordings");
    dock.outputWidgets = {&stream};
    dock.UpdateStartMenu();
    dock.UpdateStartMenu();
    assert(menu->actions().size() == 1 && menu->actions().first()->text() == "Start All Streams");
    dock.stopAllButton->click();
    assert((dock.calls == std::vector<int>{0,1,2,0,0,-1}));
    puts("PASS: primary click, duplicate prevention, arrow/cancel, streams only, recordings only, profile reload, Stop All");
}
'''
with tempfile.TemporaryDirectory(prefix="aitum-start-all-") as tmp:
    path = Path(tmp)
    cpp = path / "toolbar.cpp"
    cpp.write_text(fixture)
    images = next((root / ".deps").glob("obs-studio-*/frontend/forms/images/media"))
    icons = path / "icons.qrc"
    icons.write_text('<RCC><qresource prefix="/res/images/media">' +
                     ''.join(f'<file alias="{name}">{images / name}</file>'
                             for name in ("media_play.svg", "media_stop.svg")) + '</qresource></RCC>')
    for name, manifest in (("obs", icons), ("aitum", root / "resources.qrc")):
        subprocess.run([str(qt / "libexec/rcc"), "--binary", str(manifest), "-o", str(path / (name + ".rcc"))],
                       check=True)
    subprocess.run(["xcrun", "clang++", "-std=c++17", "-F" + str(qt / "lib"),
                    "-framework", "QtWidgets", "-framework", "QtGui", "-framework", "QtCore",
                    "-Wl,-rpath," + str(qt / "lib"), str(cpp), "-o", str(path / "toolbar")], check=True)
    subprocess.run([str(path / "toolbar")] + ([str(args.preview)] if args.preview else []), check=True, cwd=path, timeout=15,
                   env={**os.environ, "QT_QPA_PLATFORM": "offscreen", "QT_PLUGIN_PATH": str(qt / "plugins")})
