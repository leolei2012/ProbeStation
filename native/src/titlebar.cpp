#include "titlebar.h"
#include "window.h"
#include <QtWidgets>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif

namespace ps {
namespace {
#ifdef Q_OS_WIN
void applyWindowFrame(QWidget *owner) {
    if (QGuiApplication::platformName() != "windows" || !owner->internalWinId())
        return;
    // MinGW 13's Windows headers predate DWMWA_WINDOW_CORNER_PREFERENCE and DWMWCP_ROUND.
    constexpr DWORD cornerPreference = 33;
    constexpr DWORD round = 2;
    const auto hwnd = reinterpret_cast<HWND>(owner->internalWinId());
    // A Qt frameless window normally has WS_POPUP without a sizing frame. Hit testing alone
    // changes the cursor, but Windows also needs WS_THICKFRAME to start its resize loop.
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (!owner->isFullScreen() && !(style & WS_THICKFRAME)) {
        SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_MINIMIZEBOX);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE |
                                                 SWP_NOZORDER | SWP_NOACTIVATE);
    }
    DwmSetWindowAttribute(hwnd, cornerPreference, &round, sizeof(round));
}
#endif

QIcon stationIcon() {
    QPixmap image(96, 96);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#3275de"));
    p.drawRoundedRect(image.rect(), 24, 24);
    p.setPen(QPen(Qt::white, 8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(QPolygonF{{13, 51}, {30, 51}, {40, 24}, {56, 72}, {65, 43}, {82, 43}});
    return QIcon(image);
}

class SidebarButton final : public QAbstractButton {
  public:
    SidebarButton(Window *owner, QWidget *parent) : QAbstractButton(parent), station(owner) {
        setObjectName("sidebarToggle");
        setFixedSize(60, 30);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        auto refresh = [this] {
            setVisible(station->deviceId() > 0);
            const auto label = station->hasSidebar() ? tr("收起工程栏") : tr("展开工程栏");
            setAccessibleName(label);
            setToolTip(label + " (Ctrl+B)");
            update();
        };
        connect(station, &Window::selectionChanged, this, refresh);
        connect(station, &Window::sidebarChanged, this, refresh);
        connect(this, &QAbstractButton::clicked, this, [this] { station->setSidebar(!station->hasSidebar()); });
        refresh();
    }

  private:
    Window *station;
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto ink = palette().color(underMouse() || hasFocus() ? QPalette::WindowText
                                                                   : QPalette::PlaceholderText);
        if (underMouse() || hasFocus() || isDown()) {
            p.setPen(Qt::NoPen);
            p.setBrush(palette().color(isDown() ? QPalette::Highlight : QPalette::Midlight));
            p.drawRoundedRect(rect(), 7, 7);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawRoundedRect(QRectF(7, 9, 14, 12), 3, 3);
        p.drawLine(QPointF(12, 9.5), QPointF(12, 20.5));
        const qreal direction = station->hasSidebar() ? -1 : 1;
        p.drawPolyline(QPolygonF{{46 - direction * 2, 10.5}, {46 + direction * 2.5, 15},
                                 {46 - direction * 2, 19.5}});
    }
};

class DockButton final : public QAbstractButton {
  public:
    enum Action { Float, Close };
    DockButton(QDockWidget *dock, Action action, QWidget *parent)
        : QAbstractButton(parent), dock(dock), action(action) {
        setObjectName(action == Close ? "dockClose" : "dockFloat");
        setFixedSize(36, 32);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        if (action == Close)
            connect(this, &QAbstractButton::clicked, dock, &QDockWidget::close);
        else {
            connect(this, &QAbstractButton::clicked, dock,
                    [dock] { dock->setFloating(!dock->isFloating()); });
            connect(dock, &QDockWidget::topLevelChanged, this, &DockButton::updateLabel);
        }
        updateLabel();
    }

  private:
    QDockWidget *dock;
    Action action;
    void updateLabel() {
        const QString label = action == Close ? "关闭面板" : dock->isFloating() ? "停靠回主窗口" : "浮动面板";
        setAccessibleName(label);
        setToolTip(label);
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool highlight = underMouse() || isDown();
        const bool closing = action == Close && highlight;
        const auto ink = closing ? QColor(Qt::white) : palette().color(QPalette::WindowText);
        if (highlight || hasFocus()) {
            p.setBrush(closing ? QColor(isDown() ? "#bc2531" : "#d52a36")
                               : palette().color(isDown() ? QPalette::Highlight : QPalette::Midlight));
            p.setPen(hasFocus() ? QPen(ink) : QPen(Qt::NoPen));
            p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 6, 6);
        }
        p.translate(width() / 2, height() / 2);
        p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        if (action == Close) {
            p.drawLine(-6, -6, 6, 6);
            p.drawLine(-6, 6, 6, -6);
        } else if (dock->isFloating()) {
            p.drawRoundedRect(QRectF(-8, -7, 16, 14), 2, 2);
            p.drawLine(2, -7, 2, 7);
        } else {
            p.drawPolyline(QPolygon{{-2, -6}, {-7, -6}, {-7, 7}, {6, 7}, {6, 2}});
            p.drawPolyline(QPolygon{{1, -7}, {7, -7}, {7, -1}});
            p.drawLine(7, -7, -1, 1);
        }
    }
};

class CaptionButton final : public QAbstractButton {
  public:
    enum Action { Minimize, Maximize, Close };
    explicit CaptionButton(Action action, const QString &name, QWidget *parent)
        : QAbstractButton(parent), action(action) {
        setFixedSize(46, parent->height());
        setToolTip(name);
        setAccessibleName(name);
        setFocusPolicy(Qt::NoFocus);
        setObjectName(QStringList{"minimizeWindow", "maximizeWindow", "closeWindow"}.at(action));
    }

  private:
    Action action;
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        bool highlight = underMouse() || isDown();
        bool close = highlight && action == Close;
        if (highlight)
            p.fillRect(rect(), close ? QColor(isDown() ? "#bc2531" : "#d52a36")
                                     : palette().color(isDown() ? QPalette::Highlight : QPalette::Midlight));
        p.setPen(close ? Qt::white : palette().color(QPalette::WindowText));
        p.translate(width() / 2, height() / 2);
        if (action == Minimize)
            p.drawLine(-5, 0, 5, 0);
        else if (action == Close) {
            p.setRenderHint(QPainter::Antialiasing);
            p.drawLine(-5, -5, 5, 5);
            p.drawLine(-5, 5, 5, -5);
        } else if (window()->isMaximized()) {
            p.drawRect(-5, -3, 8, 8);
            p.drawPolyline(QPolygon{{-3, -4}, {-3, -5}, {5, -5}, {5, 3}, {4, 3}});
        } else
            p.drawRect(-5, -5, 10, 10);
    }
};
} // namespace

QDockWidget *createPanelDock(QWidget *owner, const QString &title, const QString &name,
                             QWidget *tools) {
    auto dock = new QDockWidget(title, owner);
    dock->setObjectName(name);
    auto header = new QWidget(dock);
    auto row = new QHBoxLayout(header);
    row->setContentsMargins(12, 3, 5, 3);
    row->setSpacing(4);
    auto label = new QLabel(title, header);
    label->setObjectName("dockTitle");
    // Leave the title and unused area available for Qt's drag and double-click gestures.
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(label, tools ? 0 : 1);
    if (tools)
        row->addWidget(tools, 1);
    row->addWidget(new DockButton(dock, DockButton::Float, header));
    row->addWidget(new DockButton(dock, DockButton::Close, header));
    dock->setTitleBarWidget(header);
    return dock;
}

TitleBar::TitleBar(QWidget *owner) : QWidget(owner) {
    setObjectName("stationTitleBar");
    setAttribute(Qt::WA_StyledBackground);
    setFixedHeight(42);
    owner->setWindowIcon(stationIcon());
    auto row = new QHBoxLayout(this);
    row->setContentsMargins(6, 0, 0, 0);
    row->setSpacing(0);
    if (auto station = qobject_cast<Window *>(owner))
        row->addWidget(new SidebarButton(station, this));
    menus = new QMenuBar(this);
    menus->setNativeMenuBar(false);
    menus->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    row->addWidget(menus);
    row->addStretch(1);
    auto minimize = new CaptionButton(CaptionButton::Minimize, "最小化", this);
    sizeButton = new CaptionButton(CaptionButton::Maximize, "最大化", this);
    auto close = new CaptionButton(CaptionButton::Close, "关闭", this);
    row->addWidget(minimize);
    row->addWidget(sizeButton);
    row->addWidget(close);
    connect(minimize, &QAbstractButton::clicked, owner, &QWidget::showMinimized);
    connect(sizeButton, &QAbstractButton::clicked, this, &TitleBar::toggleSize);
    connect(close, &QAbstractButton::clicked, owner, &QWidget::close);
    owner->installEventFilter(this);
}
void TitleBar::toggleSize() {
    if (window()->isMaximized())
        window()->showNormal();
    else
        window()->showMaximized();
}
void TitleBar::updateSizeButton() {
    auto label = window()->isMaximized() ? "还原" : "最大化";
    sizeButton->setToolTip(label);
    sizeButton->setAccessibleName(label);
    sizeButton->update();
}
bool TitleBar::eventFilter(QObject *object, QEvent *event) {
#ifdef Q_OS_WIN
    if (event->type() == QEvent::WinIdChange || event->type() == QEvent::Show ||
        event->type() == QEvent::WindowStateChange)
        applyWindowFrame(static_cast<QWidget *>(object));
#endif
    if (event->type() == QEvent::WindowStateChange)
        updateSizeButton();
    return QWidget::eventFilter(object, event);
}
void TitleBar::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton)
        toggleSize();
}
void TitleBar::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton && window()->windowHandle())
        window()->windowHandle()->startSystemMove();
}
void TitleBar::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu(this);
    menu.addAction("还原", window(), &QWidget::showNormal)->setEnabled(window()->isMaximized());
    menu.addAction("最小化", window(), &QWidget::showMinimized);
    menu.addAction("最大化", window(), &QWidget::showMaximized)->setEnabled(!window()->isMaximized());
    menu.addSeparator();
    menu.addAction("关闭", window(), &QWidget::close);
    menu.exec(e->globalPos());
}
#ifdef Q_OS_WIN
bool Window::nativeEvent(const QByteArray &type, void *message, qintptr *result) {
    auto msg = static_cast<MSG *>(message);
    if (msg->message == WM_NCCALCSIZE) {
        // Keep the entire frame available to our title bar. Maximized sizing frames extend
        // outside the work area, so constrain only the client in that state.
        if (!isFullScreen() && IsZoomed(msg->hwnd)) {
            auto rect = reinterpret_cast<RECT *>(msg->lParam); // also NCCALCSIZE_PARAMS::rgrc[0]
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (GetMonitorInfoW(MonitorFromRect(rect, MONITOR_DEFAULTTONEAREST), &monitor))
                IntersectRect(rect, rect, &monitor.rcWork);
        }
        *result = 0;
        return true;
    }
    if (msg->message == WM_NCHITTEST && !isMaximized() && !isFullScreen()) {
        // Coordinates in WM_NCHITTEST are signed physical pixels, including on secondary monitors.
        POINT pt{short(LOWORD(msg->lParam)), short(HIWORD(msg->lParam))};
        RECT r{};
        ScreenToClient(msg->hwnd, &pt);
        GetClientRect(msg->hwnd, &r);
        const int edge = qRound(7 * devicePixelRatioF());
        const bool left = pt.x < edge, right = pt.x >= r.right - edge;
        const bool top = pt.y < edge, bottom = pt.y >= r.bottom - edge;
        if (left || right || top || bottom) {
            if (top)
                *result = left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
            else if (bottom)
                *result = left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
            else
                *result = left ? HTLEFT : HTRIGHT;
            return true;
        }
    }
    return QMainWindow::nativeEvent(type, message, result);
}
#endif
} // namespace ps
