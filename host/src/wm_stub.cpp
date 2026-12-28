#include "wm.h"
// Three made-up windows, so workspaces, layouts and previews have something.
class StubWm : public NativeWm {
public:
    using NativeWm::NativeWm;
    void start() override
    {
        QTimer::singleShot(0, this, [this] {
            const char *cls[] = {"kitty", "org.gnome.Nautilus", "brave-origin"};
            for (int i = 0; i < 3; ++i) {
                Win w; w.id = 0x1000 + i; w.title = w.initialTitle = QString("Window %1").arg(i); w.cls = cls[i]; w.pid = 100 + i;
                w.floatRect = {200, 200, 640, 400};
                emit opened(w);
            }
        });
    }
    void place(const QList<Frame> &f) override { if (qEnvironmentVariableIsSet("ASTRAL_WM_TRACE")) for (const Frame &x : f) qInfo() << "place" << Qt::hex << x.id << x.rect << x.alpha << x.visible; }
    void focus(quintptr id) override { QMetaObject::invokeMethod(this, [this, id] { emit focused(id); }, Qt::QueuedConnection); }
    void close(quintptr id) override { emit gone(id); }
};
NativeWm *NativeWm::create(QObject *p) { return new StubWm(p); }
