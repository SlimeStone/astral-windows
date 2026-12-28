#pragma once
// The Plymouth theme's part: the boot dial over the desktop until the shell is
// up, and the closing animation before Windows shuts down.
#include <QGuiApplication>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QQmlEngine>
#include <QQuickView>
namespace splash {
class Boot : public QObject {
    Q_OBJECT
public:
    ~Boot() override;
    void show();
    void finish(); // the shell has loaded: let the dial complete, then fade out
private:
    QPointer<QProcess> m_dial;
};
int run(QGuiApplication &app, const QString &kind);
void leave(const QString &how); // play it, then really leave
}
