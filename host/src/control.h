#pragma once
// Astral Control: turns the desktop on and off, and picks its theme.
// astral-control.exe, or astral.exe --control
#include <QDateTime>
#include <QGuiApplication>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <QVariantAnimation>
#include <functional>

namespace control {
int run(QGuiApplication &app);
QByteArray show(); // a second start asks the first to come to the front

// A theme's folder, read and checked (docs/themes.md). On trouble `error`
// says what, in words for the theme's author.
struct Theme {
    QString id, dir, error;
    bool mine = false; // the user added it
    QVariantMap about;
};
Theme readTheme(const QString &dir, const QStringList &styles);
}

class ControlBackend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)       // off starting on stopping stuck
    Q_PROPERTY(bool installed READ installed CONSTANT)
    Q_PROPERTY(QVariantList themes READ themes NOTIFY themesChanged)
    Q_PROPERTY(QVariantList broken READ broken NOTIFY themesChanged) // { name, error }
    Q_PROPERTY(QString current READ current NOTIFY currentChanged) // the theme in use
    Q_PROPERTY(QString applying READ applying NOTIFY applyingChanged)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY colorsChanged)
    Q_PROPERTY(QVariantMap options READ options NOTIFY optionsChanged)

public:
    explicit ControlBackend(QObject *parent = nullptr);
    QString state() const { return m_state; }
    bool installed() const;
    QVariantList themes() const;
    QVariantList broken() const;
    QString current() const { return m_current; }
    QString applying() const { return m_applying; }
    QVariantMap colors() const { return m_colors; }
    QVariantMap options() const { return m_options; }

    Q_INVOKABLE void turnOn();
    Q_INVOKABLE void turnOff();
    Q_INVOKABLE void forceOff();              // for a shell that no longer answers
    Q_INVOKABLE void apply(const QString &id);
    Q_INVOKABLE void setOption(const QString &key, const QVariant &value);
    Q_INVOKABLE void addThemes(const QVariantList &urls); // folders, zips, or a theme.json
    Q_INVOKABLE void chooseTheme();
    Q_INVOKABLE void removeTheme(const QString &id);
    Q_INVOKABLE void openThemesFolder();
    Q_INVOKABLE void dress(QObject *window);  // the title bar in our colours

signals:
    void stateChanged();
    void themesChanged();
    void currentChanged();
    void applyingChanged();
    void colorsChanged();
    void optionsChanged();
    void said(const QString &text, bool bad);
    void added(const QString &id);

private:
    void look();                              // what's changed since the last look
    void setState(const QString &s);
    void ask(const QJsonObject &request, std::function<void(bool, const QJsonObject &)> then = {});
    void readThemes();
    void readCurrent();
    void readColors();
    void readOptions();
    void addOne(const QString &path);
    void addFolder(const QString &dir);
    void recolour(const QString &picture);
    void applied(const QString &trouble = {});

    QTimer m_tick;
    QString m_state = "off", m_current, m_applying;
    QDateTime m_since;                        // the state began
    bool m_asking = false, m_answered = false;
    QList<control::Theme> m_themes;
    QStringList m_styles;
    QByteArray m_themesSeen;
    QHash<QString, qint64> m_seen;            // files, by when they changed
    QVariantMap m_colors, m_options;
    QVariantAnimation m_fade;                 // from one theme's colours to the next's
    QList<QObject *> m_windows;
};
