#pragma once
// The `Quickshell.Io` module.
#include <QFileSystemWatcher>
#include <QJSValue>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QProcess>
#include <QQmlListProperty>
#include <QQmlParserStatus>
#include <QTimer>
#include <cstdio>
#undef stdin // macros on Windows, property names here
#undef stdout
#undef stderr

void resolveCommand(const QStringList &command, QString *program, QStringList *args);
QProcessEnvironment childEnvironment(const QVariantMap &extra, bool clear);
void hideConsole(QProcess &p);

class DataStreamParser : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void feed(const QByteArray &) = 0;
    virtual void finish() = 0;
    virtual void reset() = 0;
signals:
    void read(const QString &data);
};
class SplitParser : public DataStreamParser {
    Q_OBJECT
    Q_PROPERTY(QString splitMarker MEMBER m_marker NOTIFY splitMarkerChanged)
public:
    using DataStreamParser::DataStreamParser;
    void feed(const QByteArray &d) override;
    void finish() override;
    void reset() override { m_buf.clear(); }
signals:
    void splitMarkerChanged();
private:
    QString m_marker = "\n";
    QByteArray m_buf;
};
class StdioCollector : public DataStreamParser {
    Q_OBJECT
    Q_PROPERTY(QString text READ text NOTIFY dataChanged)
    Q_PROPERTY(QByteArray data READ data NOTIFY dataChanged)
    Q_PROPERTY(bool waitForEnd MEMBER m_wait NOTIFY waitForEndChanged)
public:
    using DataStreamParser::DataStreamParser;
    QString text() const { return QString::fromUtf8(m_done); }
    QByteArray data() const { return m_done; }
    void feed(const QByteArray &d) override { m_buf += d; if (!m_wait) { m_done = m_buf; emit dataChanged(); } }
    void finish() override { m_done = m_buf; m_done.replace("\r\n", "\n"); m_buf.clear(); emit dataChanged(); emit read(text()); emit streamFinished(); }
    void reset() override { m_buf.clear(); }
signals:
    void waitForEndChanged(); void dataChanged(); void streamFinished();
private:
    QByteArray m_buf, m_done;
    bool m_wait = true;
};

class Process : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
    Q_PROPERTY(QVariant processId READ processId NOTIFY processIdChanged)
    Q_PROPERTY(QStringList command MEMBER m_command NOTIFY commandChanged)
    Q_PROPERTY(QString workingDirectory MEMBER m_cwd NOTIFY workingDirectoryChanged)
    Q_PROPERTY(QVariantMap environment MEMBER m_env NOTIFY environmentChanged)
    Q_PROPERTY(bool clearEnvironment MEMBER m_clearEnv NOTIFY environmentClearChanged)
    Q_PROPERTY(DataStreamParser *stdout MEMBER m_out NOTIFY stdoutParserChanged)
    Q_PROPERTY(DataStreamParser *stderr MEMBER m_err NOTIFY stderrParserChanged)
    Q_PROPERTY(bool stdinEnabled MEMBER m_stdin WRITE setStdinEnabled NOTIFY stdinEnabledChanged)
public:
    using QObject::QObject;
    ~Process() override;
    bool running() const { return m_process != nullptr; }
    void setRunning(bool r);
    void setStdinEnabled(bool e);
    QVariant processId() const { return m_process ? QVariant(m_process->processId()) : QVariant::fromValue(nullptr); }
    Q_INVOKABLE void exec(const QJSValue &what);
    Q_INVOKABLE void signal(int sig);
    Q_INVOKABLE void write(const QString &data);
    Q_INVOKABLE void startDetached();
    void classBegin() override {}
    void componentComplete() override { m_ready = true; sync(); }
signals:
    void started();
    void exited(int exitCode, int exitStatus);
    void runningChanged(); void processIdChanged(); void commandChanged(); void workingDirectoryChanged();
    void environmentChanged(); void environmentClearChanged(); void stdoutParserChanged(); void stderrParserChanged(); void stdinEnabledChanged();
private:
    void sync();
    void finished(int code, int status);
    QProcess *m_process = nullptr;
    QStringList m_command;
    QString m_cwd;
    QVariantMap m_env;
    bool m_clearEnv = false, m_stdin = false, m_want = false, m_ready = false, m_restart = false;
    DataStreamParser *m_out = nullptr, *m_err = nullptr;
};

class FileViewError : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    enum Enum { Success = 0, Unknown = 1, FileNotFound = 2, PermissionDenied = 3, NotAFile = 4 }; Q_ENUM(Enum)
    Q_INVOKABLE static QString toString(int e) { static const char *n[] = {"Success", "Unknown", "FileNotFound", "PermissionDenied", "NotAFile"}; return e >= 0 && e < 5 ? n[e] : "?"; }
};

class JsonObject : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
public:
    using QObject::QObject;
    QJsonObject save() const;
    void load(const QJsonObject &o);
    void classBegin() override {}
    void componentComplete() override;
signals:
    void changed(); // (not for QML: something below was set by the shell)
protected:
    int m_base = 0;
    bool m_loading = false;
private slots:
    void onPropertyChanged();
};
class JsonAdapter : public JsonObject {
    Q_OBJECT
public:
    using JsonObject::JsonObject;
signals:
    void adapterUpdated();
};

class FileView : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(bool preload MEMBER m_preload NOTIFY preloadChanged)
    Q_PROPERTY(bool blockLoading MEMBER m_blockLoading NOTIFY blockLoadingChanged)
    Q_PROPERTY(bool blockAllReads MEMBER m_blockAll NOTIFY blockAllReadsChanged)
    Q_PROPERTY(bool blockWrites MEMBER m_blockWrites NOTIFY blockWritesChanged)
    Q_PROPERTY(bool atomicWrites MEMBER m_atomic NOTIFY atomicWritesChanged)
    Q_PROPERTY(bool printErrors MEMBER m_print NOTIFY printErrorsChanged)
    Q_PROPERTY(bool watchChanges READ watching WRITE setWatching NOTIFY watchChangesChanged)
    Q_PROPERTY(JsonAdapter *adapter READ adapter WRITE setAdapter NOTIFY adapterChanged)
    Q_PROPERTY(bool loaded READ isLoaded NOTIFY loadedChanged)
    Q_PROPERTY(int revision READ revision NOTIFY dataChanged)
    Q_CLASSINFO("DefaultProperty", "adapter")
public:
    explicit FileView(QObject *p = nullptr);
    QString path() const { return m_path; }
    void setPath(const QString &p);
    bool watching() const { return m_watch; }
    void setWatching(bool w);
    JsonAdapter *adapter() const { return m_adapter; }
    void setAdapter(JsonAdapter *a);
    bool isLoaded() const { return m_loaded; }
    Q_INVOKABLE QString readText();
    Q_INVOKABLE QByteArray readData();
    int revision() const { return m_revision; }
    Q_INVOKABLE bool waitForJob() { if (m_pending) load(); return m_loaded; }
    Q_INVOKABLE void reload();
    Q_INVOKABLE void writeAdapter();
    Q_INVOKABLE void setText(const QString &t) { write(t.toUtf8()); }
    Q_INVOKABLE void setData(const QByteArray &d) { write(d); }
    void classBegin() override {}
    void componentComplete() override;
signals:
    void loaded(); void loadFailed(int error); void saved(); void saveFailed(int error); void fileChanged(); void adapterUpdated();
    void pathChanged(); void preloadChanged(); void blockLoadingChanged(); void blockAllReadsChanged(); void blockWritesChanged();
    void atomicWritesChanged(); void printErrorsChanged(); void watchChangesChanged(); void adapterChanged(); void loadedChanged();
    void textChanged(); void dataChanged();
private:
    void load();
    void write(const QByteArray &d);
    void rewatch();
    void onFs();
    void poll();
    QString m_path, m_native;
    QByteArray m_data;
    bool m_preload = true, m_blockLoading = false, m_blockAll = false, m_blockWrites = false, m_atomic = true, m_print = true, m_watch = false;
    bool m_loaded = false, m_pending = false, m_ready = false;
    QPointer<JsonAdapter> m_adapter;
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer m_loadTimer, m_fsTimer;
    int m_revision = 0;
    qint64 m_stampTime = 0, m_stampSize = -1;
};

class Socket : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected WRITE setConnected NOTIFY connectionStateChanged)
    Q_PROPERTY(QString path MEMBER m_path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(DataStreamParser *parser MEMBER m_parser NOTIFY parserChanged)
public:
    explicit Socket(QObject *p = nullptr);
    bool connected() const { return m_socket.state() == QLocalSocket::ConnectedState; }
    void setConnected(bool c);
    void setPath(const QString &p) { m_path = p; emit pathChanged(); if (m_want) setConnected(true); }
    Q_INVOKABLE void write(const QString &d) { m_socket.write(d.toUtf8()); }
    Q_INVOKABLE void flush() { m_socket.flush(); }
signals:
    void connectionStateChanged(); void pathChanged(); void parserChanged(); void error(int error);
private:
    QLocalSocket m_socket;
    QString m_path;
    DataStreamParser *m_parser = nullptr;
    bool m_want = false;
};

class IpcHandler : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(bool enabled MEMBER m_enabled NOTIFY enabledChanged)
    Q_PROPERTY(QString target MEMBER m_target NOTIFY targetChanged)
public:
    using QObject::QObject;
    ~IpcHandler() override;
    void classBegin() override {}
    void componentComplete() override;
    QString describe() const;
    // Runs a function; false with `out` saying why when it can't.
    bool call(const QString &fn, const QStringList &args, QString *out);
    static QString show();
    static bool dispatch(const QStringList &args, QString *out); // target fn args…
signals:
    void enabledChanged(); void targetChanged();
private:
    bool m_enabled = true;
    QString m_target;
    static QList<IpcHandler *> s_all;
};
void registerIo();
