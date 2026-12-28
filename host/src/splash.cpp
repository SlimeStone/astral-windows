#include "splash.h"
#include "paths.h"
#include "platform.h"
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPropertyAnimation>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QStandardItemModel>
#include <QThreadPool>
#include <QProcess>
#include <QTimer>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace splash {
static QQuickView *view(QScreen *s, const QString &mode)
{
    auto *v = new QQuickView;
    v->setFlags(Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint);
    v->setColor(QColor("#0e0707"));
    v->setResizeMode(QQuickView::SizeRootObjectToView);
    v->setScreen(s);
    v->setGeometry(s->geometry());
    v->setSource(QUrl("qrc:/astral/qml/splash/Splash.qml"));
    if (v->rootObject()) v->rootObject()->setProperty("mode", mode);
    platform::setupSurface(v, platform::Overlay, false);
    v->setCursor(Qt::BlankCursor);
    v->show();
    platform::raiseLock(v);
    return v;
}

// Loading the shell keeps its thread busy for a while, so the dial runs as a
// program of its own. It ends when it's told to, or when we're gone.
Boot::~Boot() { finish(); }
void Boot::show()
{
    m_dial = new QProcess;
    m_dial->setProgram(QCoreApplication::applicationFilePath());
    m_dial->setArguments({"--splash", "login"});
    m_dial->start();
    QObject::connect(m_dial, &QProcess::finished, m_dial, &QObject::deleteLater);
}
void Boot::finish()
{
    if (!m_dial) return;
    m_dial->write("done\n");
    m_dial->closeWriteChannel();
    m_dial = nullptr;
}
static void fadeOut(QQuickView *v)
{
    auto *a = new QPropertyAnimation(v, "opacity", v);
    a->setDuration(420); a->setStartValue(1.0); a->setEndValue(0.0); a->setEasingCurve(QEasingCurve::InOutQuad);
    a->start();
}
static int login(QGuiApplication &app, const QList<QQuickView *> &all)
{
    static std::atomic<bool> up{false};
    std::thread([] { for (int c; (c = fgetc(stdin)) != EOF && c != '\n';) {} up = true; }).detach();
    QElapsedTimer t; t.start();
    QTimer beat;
    bool landing = false;
    QObject::connect(&beat, &QTimer::timeout, &app, [&] {
        const double s = t.elapsed() / 1000.;
        bool there = true;
        for (auto *v : all) {
            platform::raiseLock(v); // the shell comes up underneath
            auto *r = v->rootObject();
            if (!r) continue;
            r->setProperty("target", 0.9 * (1 - std::exp(-s / 1.6)));
            if ((up && s > 1.6) || s > 25) r->setProperty("complete", true); // never stay in the way
            there = there && r->property("complete").toBool() && r->property("value").toDouble() >= 1;
        }
        if (!there || landing) return;
        landing = true;
        for (auto *v : all) fadeOut(v);
        QTimer::singleShot(460, &app, [] { std::_Exit(0); }); // the reader may still be waiting
    });
    beat.start(30);
    return app.exec();
}

void leave(const QString &how)
{
    static bool leaving = false;
    if (how != "shutdown" && how != "reboot") { platform::leaveSession(how); return; }
    if (leaving) return;
    leaving = true;
    for (QScreen *s : QGuiApplication::screens())
        view(s, how);
    // By now the arc has drained; Windows' own screen takes over from here.
    QTimer::singleShot(3000, qApp, [how] { platform::leaveSession(how); });
    // Something stopped it (an unsaved document): give the desktop back.
    QTimer::singleShot(45000, qApp, [] {
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (auto *v = qobject_cast<QQuickView *>(w)) v->deleteLater();
        leaving = false;
    });
}

int run(QGuiApplication &app, const QString &kind)
{
    QList<QQuickView *> all;
    for (QScreen *s : QGuiApplication::screens())
        all << view(s, kind == "login" ? QString("boot") : kind);
    if (kind == "login") return login(app, all);
    const int ms = qEnvironmentVariableIntValue("ASTRAL_SPLASH_MS") > 0 ? qEnvironmentVariableIntValue("ASTRAL_SPLASH_MS") : 5000;
    if (kind == "boot") {
        QTimer::singleShot(300, &app, [all] { for (auto *v : all) v->rootObject()->setProperty("target", 0.5); });
        QTimer::singleShot(1600, &app, [all] { for (auto *v : all) v->rootObject()->setProperty("target", 0.9); });
        QTimer::singleShot(3200, &app, [all] { for (auto *v : all) v->rootObject()->setProperty("complete", true); });
    }
    QTimer::singleShot(ms, &app, &QCoreApplication::quit);
    return app.exec();
}
}
