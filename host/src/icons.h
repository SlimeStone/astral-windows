#pragma once
#include <QQuickImageProvider>
#include <QString>
namespace icons {
QString find(const QString &name, int size); // file in the bundled icon themes, "" if none
QStringList themeRoots();
}
class IconProvider : public QQuickImageProvider {
public:
    IconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;
};
