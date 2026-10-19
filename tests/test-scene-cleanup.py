#!/usr/bin/env python3
"""Exercise the real collection-lifecycle method and removal callback with Qt's queue."""
import argparse
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("--qt-prefix", type=Path, required=True)
parser.add_argument("--callback-ref", help="Use an old removal callback to prove the regression test fails")
args = parser.parse_args()
source = (root / "src/docks/properties-dock.cpp").read_text()


def method(text, name):
    start = text.index("void PropertiesDock::" + name + "(")
    opening = text.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end]


callback_source = source if not args.callback_ref else subprocess.check_output(
    ["git", "show", args.callback_ref + ":src/docks/properties-dock.cpp"], cwd=root, text=True)
fixture = r'''
#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QMetaObject>
#include <QtCore/QObject>
#include <atomic>
#include <cassert>
#include <cstdio>
struct Item { int references = 0; };
struct OBSSceneItem {
    Item *value = nullptr;
    OBSSceneItem(Item *item = nullptr) : value(item) { if (value) ++value->references; }
    OBSSceneItem(const OBSSceneItem &other) : OBSSceneItem(other.value) {}
    ~OBSSceneItem() { if (value) --value->references; }
    OBSSceneItem &operator=(const OBSSceneItem &other) {
        if (other.value) ++other.value->references;
        if (value) --value->references;
        value = other.value; return *this;
    }
};
Q_DECLARE_METATYPE(OBSSceneItem)
using OBSSource = void *;
using obs_sceneitem_t = Item;
struct calldata_t { Item *item; };
void *calldata_ptr(calldata_t *data, const char *) { return data->item; }
constexpr int LOG_INFO = 200;
void blog(int, const char *, ...) {}
class TransformDock : public QObject {
    Q_OBJECT
public:
    OBSSceneItem item;
    int removed = 0;
public slots:
    void setItem(OBSSceneItem value) { item = value; }
    void unsetItem(OBSSceneItem value) {
        if (item.value == value.value) item = nullptr;
        ++removed;
    }
};
class FiltersDock : public QObject {
    Q_OBJECT
public slots:
    void SourceChanged(OBSSource) {}
};
TransformDock *transform_dock;
FiltersDock *filters_dock;
class PropertiesDock : public QObject {
public:
    bool exiting = false;
    std::atomic<bool> collectionChanging{false};
    void SourceChanged(OBSSource) {}
    void SetSceneCollectionChanging(bool);
    static void scene_item_remove(void *, calldata_t *);
};
'''
fixture += method(source, "SetSceneCollectionChanging") + "\n" + method(callback_source, "scene_item_remove")
fixture += r'''
int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    qRegisterMetaType<OBSSceneItem>("OBSSceneItem");
    qRegisterMetaType<OBSSource>("OBSSource");
    TransformDock transform;
    FiltersDock filters;
    PropertiesDock properties;
    transform_dock = &transform;
    filters_dock = &filters;
    Item item;
    calldata_t signal{&item};
    transform.setItem(&item);
    PropertiesDock::scene_item_remove(&properties, &signal);
    assert(item.references > 1);
    properties.SetSceneCollectionChanging(true);
    assert(item.references == 0);
    for (int i = 0; i < 100; ++i) PropertiesDock::scene_item_remove(&properties, &signal);
    assert(item.references == 0); // Teardown callbacks must not enqueue a strong scene-item reference.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    assert(transform.removed == 0);
    properties.SetSceneCollectionChanging(false);
    transform.setItem(&item);
    PropertiesDock::scene_item_remove(&properties, &signal);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    assert(transform.removed == 1 && item.references == 0);
    filters_dock = nullptr;
    transform_dock = nullptr;
    properties.SetSceneCollectionChanging(true);
    puts("PASS: queued old items are released, teardown cannot retain sources, and normal removal resumes");
}
#include "cleanup.moc"
'''
with tempfile.TemporaryDirectory(prefix="aitum-cleanup-") as temporary:
    directory = Path(temporary)
    cpp = directory / "cleanup.cpp"
    cpp.write_text(fixture)
    subprocess.run([str(args.qt_prefix / "libexec/moc"), str(cpp), "-o", str(directory / "cleanup.moc")], check=True)
    subprocess.run(["xcrun", "clang++", "-std=c++17", "-F" + str(args.qt_prefix / "lib"),
                    "-framework", "QtCore", "-Wl,-rpath," + str(args.qt_prefix / "lib"),
                    str(cpp), "-o", str(directory / "cleanup")], check=True)
    subprocess.run([str(directory / "cleanup")], check=True)
