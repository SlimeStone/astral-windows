#pragma once
// Shell surfaces: PanelWindow and PopupWindow, the layer shell's attached
// properties, the session lock, and pictures of screens and windows.
#include <functional>
#include "core.h"
#include <QQuickWindow>

namespace exclusionmode { Q_NAMESPACE
enum Enum { Normal, Ignore, Auto }; Q_ENUM_NS(Enum) }
namespace wlrlayer { Q_NAMESPACE
enum Enum { Background, Bottom, Top, Overlay }; Q_ENUM_NS(Enum) }
namespace wlrkeyboardfocus { Q_NAMESPACE
enum Enum { None, Exclusive, OnDemand }; Q_ENUM_NS(Enum) }

class ProxyWindow : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QQuickWindow *_backingWindow READ window CONSTANT)
    Q_PROPERTY(QQuickItem *contentItem READ contentItem CONSTANT)
    Q_PROPERTY(bool visible READ isVisible WRITE setVisible NOTIFY visibleChanged)
    Q_PROPERTY(bool backingWindowVisible READ backingVisible NOTIFY backingWindowVisibleChanged)
    Q_PROPERTY(int implicitWidth MEMBER m_iw WRITE setImplicitWidth NOTIFY implicitWidthChanged)
    Q_PROPERTY(int implicitHeight MEMBER m_ih WRITE setImplicitHeight NOTIFY implicitHeightChanged)
    Q_PROPERTY(int width READ width WRITE setImplicitWidth NOTIFY widthChanged)
    Q_PROPERTY(int height READ height WRITE setImplicitHeight NOTIFY heightChanged)
    Q_PROPERTY(qreal devicePixelRatio READ dpr NOTIFY screenChanged)
    Q_PROPERTY(ShellScreen *screen READ screen WRITE setScreen NOTIFY screenChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    Q_PROPERTY(Region *mask READ mask WRITE setMask NOTIFY maskChanged)
    Q_PROPERTY(bool updatesEnabled MEMBER m_updates NOTIFY updatesEnabledChanged)
    Q_PROPERTY(QQmlListProperty<QObject> data READ data)
    Q_CLASSINFO("DefaultProperty", "data")
public:
    explicit ProxyWindow(QObject *p = nullptr);
    ~ProxyWindow() override;
    static void releaseHidden(); // gives up all that unseen windows are drawn with
    static inline std::function<void()> onLetGo; // a window went, or shrank to nothing as the panels' does
    QQuickWindow *window() const { return m_window; }
    QQuickItem *contentItem() const { return m_window->contentItem(); }
    bool isVisible() const { return m_visible; }
    void setVisible(bool v);
    bool backingVisible() const { return m_window->isVisible(); }
    int width() const { return m_window->width(); }
    int height() const { return m_window->height(); }
    void setImplicitWidth(int w);
    void setImplicitHeight(int h);
    qreal dpr() const { return m_window->effectiveDevicePixelRatio(); }
    ShellScreen *screen() const;
    void setScreen(ShellScreen *s);
    QColor color() const { return m_window->color(); }
    void setColor(const QColor &c) { m_window->setColor(c); emit colorChanged(); }
    Region *mask() const { return m_mask; }
    void setMask(Region *r);
    QQmlListProperty<QObject> data();
    void classBegin() override {}
    void componentComplete() override;
    Q_INVOKABLE QPointF itemPosition(QQuickItem *i) const { return i ? i->mapToScene({}) : QPointF(); }
    Q_INVOKABLE QRectF itemRect(QQuickItem *i) const { return i ? i->mapRectToScene({0, 0, i->width(), i->height()}) : QRectF(); }
signals:
    void visibleChanged(); void backingWindowVisibleChanged(); void implicitWidthChanged(); void implicitHeightChanged();
    void widthChanged(); void heightChanged(); void screenChanged(); void colorChanged(); void maskChanged(); void updatesEnabledChanged();
    void windowConnected(); void closed(); void resourcesLost();
protected:
    virtual void place() {}
    virtual void mapped() {}
    virtual bool wantsKeys() const { return false; }
    quint64 order();
    static inline QList<ProxyWindow *> s_windows;
    static inline quint64 s_made = 0;
    const quint64 m_made = ++s_made;
    bool m_shown = false;
    bool m_parked = false;   // shown, but as small as a pixel: there's no window until it grows
    bool m_released = true; // needs a graphics device before it's shown again
    quint64 m_serial = 0;
    void giveUp();
    void map();
    void claimKeys();
    void apply();
    void updateMask();
    QQuickWindow *m_window;
    QPointer<ShellScreen> m_screen;
    QPointer<Region> m_mask;
    QTimer m_maskTimer;
    int m_iw = 100, m_ih = 100;
    bool m_visible = true, m_ready = false, m_updates = true;
    friend class LayerAttached;
};

class PanelWindow : public ProxyWindow {
    Q_OBJECT
    Q_PROPERTY(Anchors anchors MEMBER m_anchors WRITE setAnchors NOTIFY anchorsChanged)
    Q_PROPERTY(Margins margins MEMBER m_margins WRITE setMargins NOTIFY marginsChanged)
    Q_PROPERTY(int exclusiveZone MEMBER m_zone WRITE setZone NOTIFY exclusiveZoneChanged)
    Q_PROPERTY(exclusionmode::Enum exclusionMode MEMBER m_mode WRITE setMode NOTIFY exclusionModeChanged)
    Q_PROPERTY(bool aboveWindows READ above WRITE setAbove NOTIFY aboveWindowsChanged)
    Q_PROPERTY(bool focusable READ focusable WRITE setFocusable NOTIFY focusableChanged)
public:
    explicit PanelWindow(QObject *p = nullptr);
    ~PanelWindow() override;
    void setAnchors(const Anchors &a);
    void setMargins(const Margins &m);
    void setZone(int z);
    void setMode(exclusionmode::Enum m);
    bool above() const { return layer >= wlrlayer::Top; }
    void setAbove(bool a) { setLayer(a ? wlrlayer::Top : wlrlayer::Bottom); }
    bool focusable() const { return focus != wlrkeyboardfocus::None; }
    void setFocusable(bool f) { setFocus(f ? wlrkeyboardfocus::OnDemand : wlrkeyboardfocus::None); }
    void setLayer(wlrlayer::Enum l);
    void setFocus(wlrkeyboardfocus::Enum f);
    wlrlayer::Enum layer = wlrlayer::Top;
    wlrkeyboardfocus::Enum focus = wlrkeyboardfocus::None;
    QString ns = "quickshell";
    static Margins reserved(const ShellScreen *s);
    static const QList<PanelWindow *> &all() { return s_all; }
    static void replaceAll();
signals:
    void anchorsChanged(); void marginsChanged(); void exclusiveZoneChanged(); void exclusionModeChanged(); void aboveWindowsChanged(); void focusableChanged();
protected:
    void place() override;
    void mapped() override;
    bool wantsKeys() const override { return focus == wlrkeyboardfocus::OnDemand; }
private:
    QRect target() const;
    int zoneNow(Qt::Edge *edge) const;
    void zoneTouched();
    Anchors m_anchors;
    Margins m_margins;
    int m_zone = 0;
    exclusionmode::Enum m_mode = exclusionmode::Auto;
    static QList<PanelWindow *> s_all;
};

class LayerAttached : public QObject {
    Q_OBJECT
    Q_PROPERTY(wlrlayer::Enum layer READ layer WRITE setLayer NOTIFY layerChanged)
    Q_PROPERTY(QString namespace READ ns WRITE setNs NOTIFY namespaceChanged)
    Q_PROPERTY(wlrkeyboardfocus::Enum keyboardFocus READ focus WRITE setFocus NOTIFY keyboardFocusChanged)
    Q_PROPERTY(int exclusiveZone READ zone WRITE setZone NOTIFY exclusiveZoneChanged)
public:
    explicit LayerAttached(QObject *p) : QObject(p), m_w(qobject_cast<PanelWindow *>(p)) {}
    wlrlayer::Enum layer() const { return m_w ? m_w->layer : wlrlayer::Top; }
    void setLayer(wlrlayer::Enum l) { if (m_w) { m_w->setLayer(l); emit layerChanged(); } }
    QString ns() const { return m_w ? m_w->ns : QString(); }
    void setNs(const QString &n) { if (m_w) { m_w->ns = n; emit namespaceChanged(); } }
    wlrkeyboardfocus::Enum focus() const { return m_w ? m_w->focus : wlrkeyboardfocus::None; }
    void setFocus(wlrkeyboardfocus::Enum f) { if (m_w) { m_w->setFocus(f); emit keyboardFocusChanged(); } }
    int zone() const { return m_w ? m_w->property("exclusiveZone").toInt() : 0; }
    void setZone(int z) { if (m_w) { m_w->setZone(z); emit exclusiveZoneChanged(); } }
signals:
    void layerChanged(); void namespaceChanged(); void keyboardFocusChanged(); void exclusiveZoneChanged();
private:
    PanelWindow *m_w;
};
class WlrLayershell : public PanelWindow {
    Q_OBJECT
    QML_ATTACHED(LayerAttached)
public:
    using PanelWindow::PanelWindow;
    static LayerAttached *qmlAttachedProperties(QObject *o) { return new LayerAttached(o); }
};

class PopupAnchor : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *window MEMBER window NOTIFY changed)
    Q_PROPERTY(QQuickItem *item MEMBER item NOTIFY changed)
    Q_PROPERTY(Box rect MEMBER rect NOTIFY changed)
    Q_PROPERTY(Margins margins MEMBER margins NOTIFY changed)
    Q_PROPERTY(int edges MEMBER edges NOTIFY changed)
    Q_PROPERTY(int gravity MEMBER gravity NOTIFY changed)
    Q_PROPERTY(int adjustment MEMBER adjustment NOTIFY changed)
public:
    using QObject::QObject;
    QObject *window = nullptr; QQuickItem *item = nullptr; Box rect; Margins margins;
    int edges = edges::Top | edges::Left, gravity = edges::Bottom | edges::Right, adjustment = popupadjustment::Slide;
    Q_INVOKABLE void updateAnchor() { emit changed(); }
signals:
    void changed(); void anchoring();
};
class PopupWindow : public ProxyWindow {
    Q_OBJECT
    Q_PROPERTY(PopupAnchor *anchor READ anchor CONSTANT)
    Q_PROPERTY(bool grabFocus MEMBER m_grab NOTIFY grabFocusChanged)
public:
    explicit PopupWindow(QObject *p = nullptr);
    PopupAnchor *anchor() { return &m_anchor; }
signals:
    void grabFocusChanged();
protected:
    void place() override;
    void mapped() override;
private:
    PopupAnchor m_anchor;
    bool m_grab = false;
};

class LockSurface : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *contentItem READ contentItem CONSTANT)
    Q_PROPERTY(bool visible READ visible NOTIFY visibleChanged)
    Q_PROPERTY(int width READ width NOTIFY sizeChanged)
    Q_PROPERTY(int height READ height NOTIFY sizeChanged)
    Q_PROPERTY(ShellScreen *screen READ screen NOTIFY screenChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    Q_PROPERTY(QQmlListProperty<QObject> data READ data)
    Q_CLASSINFO("DefaultProperty", "data")
public:
    explicit LockSurface(QObject *p = nullptr);
    ~LockSurface() override;
    QQuickItem *contentItem() const { return m_window->contentItem(); }
    bool visible() const { return m_window->isVisible(); }
    int width() const { return m_window->width(); }
    int height() const { return m_window->height(); }
    ShellScreen *screen() const { return m_screen; }
    QColor color() const { return m_window->color(); }
    void setColor(const QColor &c) { m_window->setColor(c); emit colorChanged(); }
    QQmlListProperty<QObject> data();
    void showOn(ShellScreen *s);
    QQuickWindow *m_window;
signals:
    void visibleChanged(); void sizeChanged(); void screenChanged(); void colorChanged();
private:
    QPointer<ShellScreen> m_screen;
};
class SessionLock : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool locked READ locked WRITE setLocked NOTIFY lockStateChanged)
    Q_PROPERTY(bool secure MEMBER m_secure NOTIFY secureStateChanged)
    Q_PROPERTY(QQmlComponent *surface MEMBER m_component NOTIFY surfaceComponentChanged)
    Q_CLASSINFO("DefaultProperty", "surface")
public:
    using QObject::QObject;
    ~SessionLock() override;
    bool locked() const { return m_locked; }
    void setLocked(bool l);
signals:
    void lockStateChanged(); void secureStateChanged(); void surfaceComponentChanged();
private:
    QQmlComponent *m_component = nullptr;
    QList<LockSurface *> m_surfaces;
    bool m_locked = false, m_secure = false;
};

class ScreencopyView : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QObject *captureSource READ source WRITE setSource NOTIFY captureSourceChanged)
    Q_PROPERTY(bool paintCursor MEMBER m_cursor NOTIFY paintCursorsChanged)
    Q_PROPERTY(bool live MEMBER m_live WRITE setLive NOTIFY liveChanged)
    Q_PROPERTY(bool hasContent READ hasContent NOTIFY hasContentChanged)
    Q_PROPERTY(QSize sourceSize READ sourceSize NOTIFY sourceSizeChanged)
    Q_PROPERTY(QSizeF constraintSize MEMBER m_constraint WRITE setConstraint NOTIFY constraintSizeChanged)
public:
    explicit ScreencopyView(QQuickItem *p = nullptr);
    QObject *source() const { return m_source; }
    void setSource(QObject *s);
    void setLive(bool l);
    void setConstraint(const QSizeF &s);
    bool hasContent() const { return !m_image.isNull(); }
    QSize sourceSize() const { return m_size; }
    Q_INVOKABLE void captureFrame();
signals:
    void stopped(); void captureSourceChanged(); void paintCursorsChanged(); void liveChanged(); void hasContentChanged(); void sourceSizeChanged(); void constraintSizeChanged();
protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void itemChange(ItemChange c, const ItemChangeData &d) override;
private:
    void took(const QImage &i, const QSize &real);
    QPointer<QObject> m_source;
    QImage m_image;
    QSize m_size; // the source's; the picture may be smaller
    QTimer m_timer;
    QSizeF m_constraint;
    bool m_cursor = false, m_live = false, m_busy = false, m_dirty = false;
};
void registerWindows();
