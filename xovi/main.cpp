// The xovi extension: registers the engine as a QML singleton, and adds
// the patches (the glue in the main view, the hiding in the library's
// views) to xochitl's, and their QML.
#include "engine.h"
#include "xovi.h"

#include <QQmlEngine>

// The glue's QML, compiled in (rcc -g cpp, up to its registration code)
#include "resources.cpp"

bool qRegisterResourceData(int version, const unsigned char *tree, const unsigned char *name, const unsigned char *data);

using sync_anything::Engine;

extern "C" void _xovi_construct()
{
    qmlRegisterSingletonType<Engine>("remarkable.syncanything", 1, 0, "SyncAnything", [](QQmlEngine *, QJSEngine *) -> QObject * {
        // One engine, whatever loads the glue again
        static Engine *engine = nullptr;
        if (!engine) engine = new Engine(sync_anything::Config{});
        QQmlEngine::setObjectOwnership(engine, QQmlEngine::CppOwnership);
        return engine;
    });
    // The model the patched library views use
    qmlRegisterType(QUrl("qrc:/remarkable-sync-anything/FilterModel.qml"), "remarkable.syncanything", 1, 0, "FilterModel");
    qt_resource_rebuilder$qmldiff_add_external_diff(r$syncDiff, "remarkable-sync-anything: the glue in the main view");
    // As AppLoad does: qmldiff may process our QML, but can't fill slots yet
    qt_resource_rebuilder$qmldiff_disable_slots_while_processing();
    qRegisterResourceData(3, qt_resource_struct, qt_resource_name, qt_resource_data);
    qt_resource_rebuilder$qmldiff_enable_slots_while_processing();
}
