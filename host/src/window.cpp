#include "window.h"
#include "platform.h"
#include "wm.h"
#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlInfo>
#include <QSGImageNode>
#include <QThreadPool>
#include <private/qquickanimatorcontroller_p.h>
#include <private/qquickwindow_p.h>
#include <private/qsgcontext_p.h>
#include <private/qsgrenderloop_p.h>

static void appendTo(QQmlListProperty<QObject> *p, QObject *o)
{
    auto *w = static_cast<QQuickWindow *>(p->data);
    auto *item = qobject_cast<QQuickItem *>(o);
    if (item)
        item->setParentItem(w->contentItem());
    else
        o->setParent(p->object);
}
static QQmlListProperty<QObject> contentList(QObject *owner, QQuickWindow *w)
{
    return QQmlListProperty<QObject>(owner, w, &appendTo, nullptr, nullptr, nullptr);
}
static QQuickWindow *makeWindow()
{
    auto *w = new QQuickWindow;
    QSurfaceFormat f = w->format();
    f.setAlphaBufferSize(8);
    f.setSwapInterval(1);
    w->setFormat(f);
    w->setColor(Qt::white);
    w->setFlags(Qt::FramelessWindowHint | Qt::Tool | Qt::NoDropShadowWindowHint);
    // The shell has dozens of windows: what isn't shown lets go of its pictures.
    w->setPersistentGraphics(false);
    w->setPersistentSceneGraph(false);
    return w;
}

// ── ProxyWindow ─────────────────────────────────────────────────────────────
ProxyWindow::ProxyWindow(QObject *p) : QObject(p), m_window(makeWindow())
{
    s_windows << this;
    QQmlEngine::setObjectOwnership(m_window, QQmlEngine::CppOwnership);
    connect(m_window, &QWindow::widthChanged, this, &ProxyWindow::widthChanged);
    connect(m_window, &QWindow::heightChanged, this, &ProxyWindow::heightChanged);
    connect(m_window, &QWindow::visibleChanged, this, &ProxyWindow::backingWindowVisibleChanged);
    m_maskTimer.setSingleShot(true);
    m_maskTimer.setInterval(0);
    connect(&m_maskTimer, &QTimer::timeout, this, &ProxyWindow::updateMask);
    connect(m_window, &QWindow::widthChanged, this, [this] { m_maskTimer.start(); });
    connect(m_window, &QWindow::heightChanged, this, [this] { m_maskTimer.start(); });
    connect(m_window, &QWindow::heightChanged, this, [](int h) { if (h <= 1 && onLetGo) onLetGo(); });
    connect(m_window, &QWindow::visibleChanged, this, [](bool v) { if (!v && onLetGo) onLetGo(); });
}
// Qt's basic render loop keeps a hidden window's buffers and pictures, whatever
// setPersistentGraphics says. And while no panel is up, the window they share
// is a pixel in the corner that still holds all the last ones needed.
void ProxyWindow::releaseHidden()
{
    for (ProxyWindow *p : std::as_const(s_windows)) {
        if (!p->m_window->handle()) continue;
        if (!p->m_visible && !p->m_window->isVisible()) {
            p->giveUp();
        } else if (p->m_visible && p->m_window->width() <= 1 && p->m_window->height() <= 1) {
            p->m_parked = true;
            p->giveUp();
        }
    }
}
// The native window, its buffers and all it was drawn with. Qt means a window
// to end with that, and takes its render context and animator along. A spare
// window, never shown, supplies the context to go on with, and an animator to
// be taken in place of ours, which knows the animations.
void ProxyWindow::giveUp()
{
    m_window->destroy();
    auto *d = QQuickWindowPrivate::get(m_window);
    QSGRenderLoop *loop = d->windowManager;
    if (!d->rhi || !loop) return; // never drawn
    d->cleanupNodesOnShutdown();
    {
        QQuickWindow spare;
        auto *s = QQuickWindowPrivate::get(&spare);
        d->animationController.swap(s->animationController);
        loop->windowDestroyed(m_window);
        d->animationController.swap(s->animationController);
        d->context = s->context;
        s->context->disconnect(&spare);
        loop->removeWindow(&spare);
        s->windowManager = nullptr; // it has nothing left to clean up, as when the program ends
    }
    connect(d->context, &QSGRenderContext::initialized, m_window, &QQuickWindow::sceneGraphInitialized, Qt::DirectConnection);
    connect(d->context, &QSGRenderContext::invalidated, m_window, &QQuickWindow::sceneGraphInvalidated, Qt::DirectConnection);
    connect(d->context, SIGNAL(invalidated()), m_window, SLOT(cleanupSceneGraph()), Qt::DirectConnection);
    platform::leaveSharedGraphics(m_window);
    m_released = true;
}
void ProxyWindow::map()
{
    if (m_released) {
        platform::useSharedGraphics(m_window, m_parked);
        m_released = false;
    }
    m_window->create();
    mapped();
    updateMask();
    // One that was there all along doesn't take the keyboard by growing.
    if (m_parked) m_window->setProperty("_q_showWithoutActivating", true);
    m_window->show();
    if (m_parked) {
        m_window->setProperty("_q_showWithoutActivating", QVariant());
        m_parked = false;
        claimKeys();
    }
}
// A field that takes the keyboard while its window isn't the active one
// (Hyprland hands an on-demand surface the keys by itself).
void ProxyWindow::claimKeys()
{
    const QQuickItem *i = m_window->activeFocusItem();
    if (wantsKeys() && m_window->isVisible() && i && i != m_window->contentItem() && i->flags().testFlag(QQuickItem::ItemAcceptsInputMethod))
        platform::focusSurface(m_window);
}
ProxyWindow::~ProxyWindow()
{
    s_windows.removeAll(this);
    platform::forgetSurface(m_window);
    m_window->disconnect(this);
    m_window->hide();
    m_window->deleteLater();
    if (onLetGo) onLetGo();
}
QQmlListProperty<QObject> ProxyWindow::data() { return contentList(this, m_window); }
ShellScreen *ProxyWindow::screen() const { return m_screen ? m_screen.data() : ShellScreen::of(QGuiApplication::primaryScreen()); }
void ProxyWindow::setScreen(ShellScreen *s)
{
    if (s == m_screen)
        return;
    m_screen = s;
    emit screenChanged();
    if (m_ready) place();
}
void ProxyWindow::setImplicitWidth(int w)
{
    if (w == m_iw) return;
    m_iw = w;
    emit implicitWidthChanged();
    if (m_ready) place();
}
void ProxyWindow::setImplicitHeight(int h)
{
    if (h == m_ih) return;
    m_ih = h;
    emit implicitHeightChanged();
    if (m_ready) place();
}
void ProxyWindow::setVisible(bool v)
{
    if (v == m_visible)
        return;
    m_visible = v;
    m_parked = false;
    if (m_ready)
        apply();
    emit visibleChanged();
}
void ProxyWindow::setMask(Region *r)
{
    if (m_mask)
        m_mask->disconnect(this);
    m_mask = r;
    if (r)
        connect(r, &Region::changed, this, [this] { m_maskTimer.start(); });
    emit maskChanged();
    m_maskTimer.start();
}
void ProxyWindow::updateMask()
{
    if (!m_window->handle())
        return;
    if (!m_mask) {
        platform::setInputRegion(m_window, nullptr);
        return;
    }
    const QRegion r = m_mask->build();
    platform::setInputRegion(m_window, &r);
}
void ProxyWindow::componentComplete()
{
    m_ready = true;
    place();
    apply();
}
void ProxyWindow::apply()
{
    if (m_visible && !m_window->isVisible()) {
        place();
        if (m_window->width() <= 1 && m_window->height() <= 1) {
            order(); // its place among the others
            m_parked = true;
        } else {
            map();
        }
        emit windowConnected();
    } else if (!m_visible && m_window->isVisible()) {
        m_window->hide();
    }
}

// ── PanelWindow ─────────────────────────────────────────────────────────────
QList<PanelWindow *> PanelWindow::s_all;
PanelWindow::PanelWindow(QObject *p) : ProxyWindow(p)
{
    s_all << this;
    connect(m_window, &QQuickWindow::activeFocusItemChanged, this, &PanelWindow::claimKeys);
}
PanelWindow::~PanelWindow()
{
    s_all.removeAll(this);
    zoneTouched();
}
int PanelWindow::zoneNow(Qt::Edge *edge) const
{
    if (!m_visible || m_mode == exclusionmode::Ignore)
        return 0;
    const Anchors &a = m_anchors;
    const int n = a.left + a.right + a.top + a.bottom;
    if (n == 1)
        *edge = a.left ? Qt::LeftEdge : a.right ? Qt::RightEdge : a.top ? Qt::TopEdge : Qt::BottomEdge;
    else if (n == 3)
        *edge = !a.bottom ? Qt::TopEdge : !a.top ? Qt::BottomEdge : !a.right ? Qt::LeftEdge : Qt::RightEdge;
    else
        return 0;
    const bool vertical = *edge == Qt::TopEdge || *edge == Qt::BottomEdge;
    const int margin = *edge == Qt::TopEdge ? m_margins.top : *edge == Qt::BottomEdge ? m_margins.bottom : *edge == Qt::LeftEdge ? m_margins.left : m_margins.right;
    if (m_mode == exclusionmode::Auto)
        return qMax(0, (vertical ? m_ih : m_iw) + margin);
    return m_zone > 0 ? m_zone + margin : 0;
}
Margins PanelWindow::reserved(const ShellScreen *s)
{
    Margins m;
    for (const PanelWindow *w : std::as_const(s_all)) {
        if (!w->m_ready || w->screen() != s)
            continue;
        Qt::Edge e = Qt::TopEdge;
        const int z = w->zoneNow(&e);
        if (e == Qt::TopEdge) m.top += z;
        else if (e == Qt::BottomEdge) m.bottom += z;
        else if (e == Qt::LeftEdge) m.left += z;
        else m.right += z;
    }
    return m;
}
void PanelWindow::zoneTouched()
{
    static QTimer *t = nullptr;
    if (!t) {
        t = new QTimer(qApp);
        t->setSingleShot(true);
        QObject::connect(t, &QTimer::timeout, [] { replaceAll(); });
    }
    t->start(0);
}
void PanelWindow::replaceAll()
{
    for (PanelWindow *w : std::as_const(s_all))
        if (w->m_ready)
            w->place();
    Wm::get()->reservedChanged();
}
QRect PanelWindow::target() const
{
    const ShellScreen *s = screen();
    if (!s || !s->screen)
        return {};
    QRect area(0, 0, s->width(), s->height());
    Qt::Edge e = Qt::TopEdge;
    if (m_mode != exclusionmode::Ignore && zoneNow(&e) == 0) {
        const Margins r = reserved(s);
        area.adjust(r.left, r.top, -r.right, -r.bottom);
    }
    const Anchors &a = m_anchors;
    const Margins &m = m_margins;
    int w = a.left && a.right ? area.width() - m.left - m.right : m_iw;
    int h = a.top && a.bottom ? area.height() - m.top - m.bottom : m_ih;
    w = qMax(1, w);
    h = qMax(1, h);
    const int x = a.left ? area.x() + m.left : a.right ? area.right() + 1 - m.right - w : area.x() + (area.width() - w) / 2;
    const int y = a.top ? area.y() + m.top : a.bottom ? area.bottom() + 1 - m.bottom - h : area.y() + (area.height() - h) / 2;
    return QRect(x + s->x(), y + s->y(), w, h);
}
void PanelWindow::place()
{
    const QRect r = target();
    if (r.isEmpty())
        return;
    if (m_window->screen() != screen()->screen)
        m_window->setScreen(screen()->screen);
    if (m_window->geometry() != r)
        m_window->setGeometry(r);
    if (m_parked && r.width() > 1 && r.height() > 1)
        map();
}
// Hyprland stacks a layer's surfaces in the order they came to be. While the
// shell starts, that's the order it makes them in, whichever is shown first.
quint64 ProxyWindow::order()
{
    static quint64 later = 1000000;
    static const QDeadlineTimer starting(15000);
    if (!m_parked) m_serial = !m_shown && !starting.hasExpired() ? m_made : ++later;
    m_shown = true;
    return m_serial;
}
void PanelWindow::mapped()
{
    platform::setupSurface(m_window, platform::Layer(int(layer)), focus != wlrkeyboardfocus::None, order());
    zoneTouched();
    if (focus == wlrkeyboardfocus::Exclusive)
        QTimer::singleShot(0, this, [this] { if (m_visible) platform::focusSurface(m_window); });
}
void PanelWindow::setAnchors(const Anchors &a) { if (a == m_anchors) return; m_anchors = a; emit anchorsChanged(); if (m_ready) { place(); zoneTouched(); } }
void PanelWindow::setMargins(const Margins &m) { if (m == m_margins) return; m_margins = m; emit marginsChanged(); if (m_ready) { place(); zoneTouched(); } }
void PanelWindow::setZone(int z)
{
    if (z == m_zone && m_mode == exclusionmode::Normal) return;
    m_zone = z;
    if (m_mode == exclusionmode::Auto) { m_mode = exclusionmode::Normal; emit exclusionModeChanged(); }
    emit exclusiveZoneChanged();
    if (m_ready) zoneTouched();
}
void PanelWindow::setMode(exclusionmode::Enum m) { if (m == m_mode) return; m_mode = m; emit exclusionModeChanged(); if (m_ready) zoneTouched(); }
void PanelWindow::setLayer(wlrlayer::Enum l)
{
    if (l == layer) return;
    layer = l;
    if (m_window->handle()) platform::setSurfaceLayer(m_window, platform::Layer(int(l)));
    emit aboveWindowsChanged();
}
void PanelWindow::setFocus(wlrkeyboardfocus::Enum f)
{
    if (f == focus) return;
    const auto was = focus;
    focus = f;
    if (m_window->handle()) {
        platform::setupSurface(m_window, platform::Layer(int(layer)), f != wlrkeyboardfocus::None);
        if (f == wlrkeyboardfocus::Exclusive && m_visible)
            platform::focusSurface(m_window);
        else if (was != wlrkeyboardfocus::None && f == wlrkeyboardfocus::None && m_window->isActive())
            Wm::get()->refocus();
    }
    emit focusableChanged();
}

// ── PopupWindow ─────────────────────────────────────────────────────────────
PopupWindow::PopupWindow(QObject *p) : ProxyWindow(p)
{
    m_visible = false;
    connect(&m_anchor, &PopupAnchor::changed, this, [this] { if (m_ready && m_visible) place(); });
}
void PopupWindow::place()
{
    QQuickWindow *parent = m_anchor.item ? m_anchor.item->window() : nullptr;
    if (!parent)
        if (auto *pw = qobject_cast<ProxyWindow *>(m_anchor.window))
            parent = pw->window();
    if (!parent)
        return;
    QRectF r = m_anchor.item ? m_anchor.item->mapRectToScene({0, 0, m_anchor.item->width(), m_anchor.item->height()}) : QRectF();
    if (m_anchor.rect.w || m_anchor.rect.h || m_anchor.rect.x || m_anchor.rect.y)
        r = QRectF(r.x() + m_anchor.rect.x, r.y() + m_anchor.rect.y, m_anchor.rect.w, m_anchor.rect.h);
    r.adjust(m_anchor.margins.left, m_anchor.margins.top, -m_anchor.margins.right, -m_anchor.margins.bottom);
    r.translate(parent->position());
    const int e = m_anchor.edges, g = m_anchor.gravity;
    const auto spot = [&](int ed, int gr) {
        qreal x = ed & edges::Left ? r.left() : ed & edges::Right ? r.right() : r.center().x();
        qreal y = ed & edges::Top ? r.top() : ed & edges::Bottom ? r.bottom() : r.center().y();
        x += gr & edges::Left ? -m_iw : gr & edges::Right ? 0 : -m_iw / 2.0;
        y += gr & edges::Top ? -m_ih : gr & edges::Bottom ? 0 : -m_ih / 2.0;
        return QRectF(x, y, m_iw, m_ih);
    };
    const QRectF sc = parent->screen()->geometry();
    QRectF t = spot(e, g);
    const auto flip = [](int v, int a, int b) { return (v & ~(a | b)) | (v & a ? b : 0) | (v & b ? a : 0); };
    if ((m_anchor.adjustment & popupadjustment::FlipX) && (t.left() < sc.left() || t.right() > sc.right())) {
        const QRectF f = spot(flip(e, edges::Left, edges::Right), flip(g, edges::Left, edges::Right));
        if (f.left() >= sc.left() && f.right() <= sc.right()) t.moveLeft(f.left());
    }
    if ((m_anchor.adjustment & popupadjustment::FlipY) && (t.top() < sc.top() || t.bottom() > sc.bottom())) {
        const QRectF f = spot(flip(e, edges::Top, edges::Bottom), flip(g, edges::Top, edges::Bottom));
        if (f.top() >= sc.top() && f.bottom() <= sc.bottom()) t.moveTop(f.top());
    }
    if (m_anchor.adjustment & popupadjustment::SlideX) t.moveLeft(qBound(sc.left(), t.left(), qMax(sc.left(), sc.right() - t.width())));
    if (m_anchor.adjustment & popupadjustment::SlideY) t.moveTop(qBound(sc.top(), t.top(), qMax(sc.top(), sc.bottom() - t.height())));
    m_window->setGeometry(t.toRect());
}
void PopupWindow::mapped() { platform::setupSurface(m_window, platform::Overlay, m_grab, order()); }

// ── Session lock ────────────────────────────────────────────────────────────
LockSurface::LockSurface(QObject *p) : QObject(p), m_window(makeWindow())
{
    platform::useSharedGraphics(m_window, true);
    m_window->setColor(Qt::black);
    connect(m_window, &QWindow::visibleChanged, this, &LockSurface::visibleChanged);
    connect(m_window, &QWindow::widthChanged, this, &LockSurface::sizeChanged);
    connect(m_window, &QWindow::heightChanged, this, &LockSurface::sizeChanged);
}
LockSurface::~LockSurface() { platform::forgetSurface(m_window); m_window->disconnect(this); m_window->hide(); m_window->deleteLater(); }
QQmlListProperty<QObject> LockSurface::data() { return contentList(this, m_window); }
void LockSurface::showOn(ShellScreen *s)
{
    m_screen = s;
    emit screenChanged();
    m_window->setScreen(s->screen);
    m_window->setGeometry(s->screen->geometry());
    m_window->create();
    platform::setupSurface(m_window, platform::Overlay, true, ~0ull >> 24);
    m_window->show();
    platform::raiseLock(m_window);
}
SessionLock::~SessionLock() { if (m_locked) setLocked(false); }
void SessionLock::setLocked(bool l)
{
    if (l == m_locked)
        return;
    m_locked = l;
    if (l) {
        for (ShellScreen *s : ShellScreen::all()) {
            QObject *o = m_component ? m_component->beginCreate(m_component->creationContext()) : nullptr;
            auto *surface = qobject_cast<LockSurface *>(o);
            if (!surface) {
                qmlWarning(this) << "no lock surface: " << (m_component ? m_component->errorString() : QString());
                delete o;
                continue;
            }
            surface->setParent(this);
            m_component->completeCreate();
            surface->showOn(s);
            m_surfaces << surface;
        }
        if (m_surfaces.isEmpty()) { // never leave the user thinking it's locked
            m_locked = false;
            emit lockStateChanged();
            emit secureStateChanged();
            return;
        }
        platform::engageLockGuard(true);
        emit lockStateChanged();
        QTimer::singleShot(80, this, [this] { if (m_locked) { m_secure = true; emit secureStateChanged(); } });
    } else {
        platform::engageLockGuard(false);
        qDeleteAll(m_surfaces);
        m_surfaces.clear();
        m_secure = false;
        emit lockStateChanged();
        emit secureStateChanged();
    }
}

// ── ScreencopyView ──────────────────────────────────────────────────────────
ScreencopyView::ScreencopyView(QQuickItem *p) : QQuickItem(p)
{
    setFlag(ItemHasContents);
    m_timer.setInterval(66);
    connect(&m_timer, &QTimer::timeout, this, &ScreencopyView::captureFrame);
}
void ScreencopyView::setSource(QObject *s)
{
    if (s == m_source)
        return;
    m_source = s;
    if (!m_image.isNull()) {
        m_image = QImage();
        m_size = QSize();
        m_dirty = true;
        emit hasContentChanged();
        update();
    }
    emit captureSourceChanged();
    captureFrame();
    if (m_live && s) m_timer.start(); else m_timer.stop();
}
void ScreencopyView::setLive(bool l)
{
    if (l == m_live)
        return;
    m_live = l;
    if (l && m_source) m_timer.start(); else m_timer.stop();
    emit liveChanged();
}
void ScreencopyView::setConstraint(const QSizeF &s) { m_constraint = s; emit constraintSizeChanged(); took(m_image, m_size); }
void ScreencopyView::itemChange(ItemChange c, const ItemChangeData &d)
{
    if (c == ItemVisibleHasChanged) {
        if (d.boolValue && m_live && m_source) m_timer.start();
        else if (!d.boolValue) m_timer.stop();
    }
    QQuickItem::itemChange(c, d);
}
void ScreencopyView::captureFrame()
{
    if (!m_source || m_busy)
        return;
    quintptr hwnd = 0;
    QRect screen;
    if (auto *s = qobject_cast<ShellScreen *>(m_source))
        screen = s->nativeGeometry();
    else
        hwnd = Wm::windowOf(m_source);
    if (!hwnd && screen.isEmpty())
        return;
    m_busy = true;
    // A thumbnail needs no picture of the whole window: twice what it shows is plenty.
    const QSizeF shown = mapRectToScene({0, 0, width(), height()}).size().expandedTo(size()) * 2 * (window() ? window()->effectiveDevicePixelRatio() : 1);
    QPointer<ScreencopyView> self(this);
    QThreadPool::globalInstance()->start([self, hwnd, screen, shown] {
        QImage i = hwnd ? platform::grabWindow(hwnd) : platform::grabScreen(screen);
        const QSize real = i.size();
        if (!shown.isEmpty() && shown.width() < real.width() && shown.height() < real.height())
            i = i.scaled(shown.toSize(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        QMetaObject::invokeMethod(qApp, [self, i, real] { if (self) { self->m_busy = false; self->took(i, real); } });
    });
}
void ScreencopyView::took(const QImage &i, const QSize &real)
{
    if (i.isNull())
        return;
    const bool first = m_image.isNull(), size = real != m_size;
    m_image = i;
    m_size = real;
    m_dirty = true;
    if (!m_constraint.isEmpty()) {
        const QSizeF s = QSizeF(real).scaled(m_constraint, Qt::KeepAspectRatio);
        setImplicitSize(s.width(), s.height());
    } else {
        setImplicitSize(real.width(), real.height());
    }
    if (size) emit sourceSizeChanged();
    if (first) emit hasContentChanged();
    update();
}
QSGNode *ScreencopyView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *n = static_cast<QSGImageNode *>(old);
    if (m_image.isNull() || width() <= 0 || height() <= 0) {
        delete n;
        return nullptr;
    }
    if (!n) {
        n = window()->createImageNode();
        n->setOwnsTexture(true);
        n->setFiltering(QSGTexture::Linear);
        n->setMipmapFiltering(QSGTexture::Linear);
        m_dirty = true;
    }
    if (m_dirty) {
        n->setTexture(window()->createTextureFromImage(m_image, QQuickWindow::TextureHasMipmaps));
        m_dirty = false;
    }
    n->setRect(0, 0, width(), height());
    return n;
}

void registerWindows()
{
    const char *u = "Quickshell", *w = "Quickshell.Wayland";
    qRegisterMetaType<Anchors>();
    qRegisterMetaType<Margins>();
    qRegisterMetaType<Box>();
    qmlRegisterType<PanelWindow>(u, 1, 0, "PanelWindow");
    qmlRegisterType<PopupWindow>(u, 1, 0, "PopupWindow");
    qmlRegisterUncreatableType<PopupAnchor>(u, 1, 0, "PopupAnchor", "");
    qmlRegisterUncreatableMetaObject(exclusionmode::staticMetaObject, u, 1, 0, "ExclusionMode", "");
    qmlRegisterType<WlrLayershell>(w, 1, 0, "WlrLayershell");
    qmlRegisterUncreatableMetaObject(wlrlayer::staticMetaObject, w, 1, 0, "WlrLayer", "");
    qmlRegisterUncreatableMetaObject(wlrkeyboardfocus::staticMetaObject, w, 1, 0, "WlrKeyboardFocus", "");
    qmlRegisterType<SessionLock>(w, 1, 0, "WlSessionLock");
    qmlRegisterType<LockSurface>(w, 1, 0, "WlSessionLockSurface");
    qmlRegisterType<ScreencopyView>(w, 1, 0, "ScreencopyView");
}
