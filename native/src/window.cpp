#include "window.h"
#include "archive.h"
#include "runtime_log.h"
#include "board.h"
#include "live.h"
#include "panels.h"
#include "widgets.h"
#include "hmi.h"
#include "projects.h"
#include "plot.h"
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWidget>
#include "editor.h"
#include "titlebar.h"
#include "systemtray.h"
#include "assistant.h"
#include "operations.h"
#include "sheets.h"
#include <QtWidgets>
#include <cmath>

static void registerQuickUi() {
    Q_INIT_RESOURCE(frontend);
    Q_INIT_RESOURCE(examples);
    Q_INIT_RESOURCE(widgetExamples);
    QQuickStyle::setStyle("Basic");
    qmlRegisterType<ps::Plot>("ProbeStation", 1, 0, "Plot");
}
namespace ps {
namespace {
// Enough for the live toolbar, column headings, a group and at least one reading.
constexpr int liveTableMinimum = 184;

QString windowText(int seconds) {
    if (seconds % 3600 == 0)
        return QString("%1 小时").arg(seconds / 3600);
    if (seconds % 60 == 0)
        return QString("%1 分钟").arg(seconds / 60);
    return QString("%1 秒").arg(seconds);
}

void editLiveWindow(Live *live, QWidget *owner) {
    auto dialog = new QDialog(owner->window());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("customLiveWindow");
    dialog->setWindowTitle("自定义时间窗口");
    dialog->setMinimumWidth(330);
    auto form = new QFormLayout(dialog);
    form->setContentsMargins(20, 18, 20, 18);
    form->setSpacing(12);
    auto duration = new QLineEdit(dialog);
    duration->setObjectName("liveDuration");
    auto unit = new QComboBox(dialog);
    unit->setObjectName("liveDurationUnit");
    unit->addItem("秒", 1);
    unit->addItem("分钟", 60);
    unit->addItem("小时", 3600);
    const int seconds = live->windowSeconds();
    unit->setCurrentIndex(seconds % 3600 == 0 ? 2 : seconds % 60 == 0 ? 1 : 0);
    duration->setText(QString::number(seconds / unit->currentData().toInt()));
    auto row = new QHBoxLayout;
    row->addWidget(duration, 1);
    row->addWidget(unit);
    form->addRow("显示最近", row);
    auto hint = new QLabel("窗口跟随最新采样移动，最短 1 秒。");
    hint->setWordWrap(true);
    form->addRow(hint);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("应用");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(live, &Live::deviceReset, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=] {
        const double value = duration->text().trimmed().toDouble() * unit->currentData().toInt();
        if (!qIsFinite(value) || value < 1 || value > std::numeric_limits<int>::max() ||
            std::abs(value - std::round(value)) > 1e-6) {
            hint->setText("请输入可换算为正整数秒的时长。");
            duration->setFocus();
            duration->selectAll();
            return;
        }
        live->setWindowSeconds(qRound(value));
        dialog->accept();
    });
    duration->selectAll();
    dialog->open();
}

void setupLiveWindow(QToolButton *button, Live *live) {
    button->setAccessibleName("实时曲线时间窗口");
    button->setPopupMode(QToolButton::InstantPopup);
    auto menu = new QMenu(button);
    button->setMenu(menu);
    for (int seconds : {10, 30, 60, 300, 600, 1800, 3600}) {
        auto action = menu->addAction(windowText(seconds));
        action->setData(seconds);
        action->setCheckable(true);
        QObject::connect(action, &QAction::triggered, live, [live, seconds] { live->setWindowSeconds(seconds); });
    }
    menu->addSeparator();
    auto custom = menu->addAction("自定义…");
    custom->setCheckable(true);
    QObject::connect(custom, &QAction::triggered, button, [=] { editLiveWindow(live, button); });
    auto sync = [=] {
        const int seconds = live->windowSeconds();
        const auto text = windowText(seconds);
        button->setText(text);
        button->setToolTip("时间窗口 · 最近 " + text + "\n重新选择即可恢复跟随最新采样");
        bool preset = false;
        for (auto action : menu->actions()) {
            if (!action->data().isValid())
                continue;
            action->setChecked(action->data().toInt() == seconds);
            preset |= action->isChecked();
        }
        custom->setChecked(!preset);
    };
    QObject::connect(live, &Live::curvesChanged, button, sync);
    QObject::connect(menu, &QMenu::aboutToShow, button, sync);
    QObject::connect(live, &Live::deviceReset, menu, &QMenu::close);
    sync();
}

// Both plots use the same title bar tools. A dock can move without replacing its plot.
class CurveTools final : public QWidget {
    QHBoxLayout *row;
    QLabel *count;
    QList<QToolButton *> controls;
    QList<QToolButton *> collapsible;
    QToolButton *duration = nullptr, *more = nullptr;

    void arrangeTools() {
        if (!more)
            return;
        int remaining = width() - duration->sizeHint().width() - 18;
        count->setVisible(remaining >= 270);
        if (!count->isHidden())
            remaining -= count->sizeHint().width() + row->spacing();
        int total = 0;
        for (auto b : std::as_const(collapsible))
            total += b->sizeHint().width() + row->spacing();
        const bool compact = total > remaining;
        more->setVisible(compact);
        if (compact)
            remaining -= more->sizeHint().width() + row->spacing();
        const bool showBothModes =
            remaining >= collapsible[0]->sizeHint().width() + collapsible[1]->sizeHint().width() + 2 * row->spacing();
        for (auto b : std::as_const(collapsible)) {
            const int needed = b->sizeHint().width() + row->spacing();
            const bool mode = b == collapsible[0] || b == collapsible[1];
            b->setVisible(mode ? showBothModes : remaining >= needed);
            if (!b->isHidden())
                remaining -= needed;
        }
    }
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        arrangeTools();
    }

  public:
    explicit CurveTools(const QString &countName) {
        setObjectName("curveTools");
        row = new QHBoxLayout(this);
        row->setContentsMargins(4, 0, 0, 0);
        row->setSpacing(4);
        count = new QLabel;
        count->setObjectName(countName);
        count->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addWidget(count);
        row->addSpacing(6);
    }
    QToolButton *tool(const QString &name, const QString &title) {
        auto b = new QToolButton;
        b->setObjectName(name);
        b->setText(title);
        b->setCursor(Qt::PointingHandCursor);
        b->setAutoRaise(true);
        row->addWidget(b);
        return b;
    }
    void addControls(const QString &prefix, std::function<Plot *()> currentPlot) {
        auto hint = new QLabel("滚轮缩放 · 拖动平移 · Shift 拖动框选 · 双击复位");
        hint->setObjectName("curveHint");
        hint->setAttribute(Qt::WA_TransparentForMouseEvents);
        hint->setAlignment(Qt::AlignCenter);
        QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        policy.setRetainSizeWhenHidden(true);
        hint->setSizePolicy(policy);
        row->addWidget(hint, 1);
        auto add = [&](const QString &name, const QString &label, void (Plot::*action)()) {
            auto button = tool(prefix + name, label);
            controls << button;
            connect(button, &QToolButton::clicked, this, [currentPlot, action] {
                if (auto plot = currentPlot())
                    (plot->*action)();
            });
        };
        add("Ticks", "刻度", &Plot::editTicks);
        add("FitY", "适配 Y", &Plot::fitY);
        add("Reset", "显示全部", &Plot::resetView);
    }
    void makeResponsive(QToolButton *window, QToolButton *physical, QToolButton *raw,
                        QToolButton *clear, QToolButton *enlarge) {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        duration = window;
        // Pin the time window. Less frequent actions move into a menu on narrow docks.
        collapsible = {physical, raw, controls.last(), enlarge, controls.first(), controls.at(1), clear};
        more = tool("liveMore", "更多");
        more->setPopupMode(QToolButton::InstantPopup);
        auto menu = new QMenu(more);
        more->setMenu(menu);
        connect(menu, &QMenu::aboutToShow, this, [this, menu] {
            menu->clear();
            for (auto b : std::as_const(collapsible)) {
                if (!b->isHidden())
                    continue;
                auto action = menu->addAction(b->text(), b, &QToolButton::click);
                action->setEnabled(b->isEnabled());
                action->setCheckable(b->isCheckable());
                action->setChecked(b->isChecked());
            }
        });
    }
    void setCount(int size) {
        count->setText(QString("%1 条").arg(size));
        for (auto button : std::as_const(controls))
            button->setEnabled(size > 0);
        arrangeTools();
    }
};

QString statusColor(const QString &tone, bool dark) {
    if (tone == "good")
        return dark ? "#4bc7a2" : "#087855";
    if (tone == "warn")
        return dark ? "#f5b94c" : "#986000";
    if (tone == "bad")
        return dark ? "#ef6561" : "#b42318";
    return {};
}

// Keep the two commands anchored above the footer as groups fail or recover.
// A scrollable widget keeps many failures from pushing either command off screen.
class DeviceMenu final : public QMenu {
    QWidgetAction *details = new QWidgetAction(this);
    QLabel *transport = new QLabel;
    QLabel *linkValue = new QLabel;
    QLabel *protocolValue = new QLabel;
    QLabel *reason = new QLabel;
    QWidgetAction *issues = new QWidgetAction(this);
    QAction *separator = new QAction(this);
    QScrollArea *scroll = new QScrollArea;
    QList<MasterHealth::GroupFailure> listed;
    int enabled = 0;

  public:
    explicit DeviceMenu(QWidget *parent) : QMenu(parent) {
        setObjectName("deviceCommands");
        auto *header = new QWidget;
        header->setMinimumWidth(242);
        auto *layout = new QGridLayout(header);
        layout->setContentsMargins(12, 8, 12, 8);
        layout->setHorizontalSpacing(24);
        layout->setVerticalSpacing(5);
        layout->setColumnStretch(1, 1);
        layout->addWidget(transport, 0, 0);
        layout->addWidget(linkValue, 0, 1, Qt::AlignRight);
        layout->addWidget(new QLabel("Modbus"), 1, 0);
        layout->addWidget(protocolValue, 1, 1, Qt::AlignRight);
        layout->addWidget(reason, 2, 0, 1, 2);
        transport->setObjectName("transportName");
        linkValue->setObjectName("transportValue");
        protocolValue->setObjectName("protocolValue");
        reason->setObjectName("secondary");
        reason->setTextFormat(Qt::PlainText);
        details->setDefaultWidget(header);
        separator->setSeparator(true);
        scroll->setObjectName("modbusFailures");
        scroll->setFocusPolicy(Qt::NoFocus);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setBackgroundRole(QPalette::Base);
        issues->setDefaultWidget(scroll);
    }

    void sync(const MasterHealth::Status &status, bool serial, bool dark) {
        const QPoint bottom = geometry().bottomLeft();
        const bool master = !status.link.isEmpty();
        if (master) {
            const auto name = serial ? QStringLiteral("串口") : QStringLiteral("TCP");
            transport->setText(name);
            auto display = [dark](QLabel *label, const QString &text, const QString &tone) {
                label->setText(text);
                const auto style = "color:" + statusColor(tone, dark) + ";";
                if (label->styleSheet() != style)
                    label->setStyleSheet(style);
            };
            const auto link = status.link.startsWith(name) ? status.link.mid(name.size()).trimmed() : status.link;
            display(linkValue, link, status.linkError ? "bad" : status.ready ? "good" : "warn");
            display(protocolValue, status.modbus.section(u' ', 1),
                    status.partialFailure() || status.awaiting ? "warn" : status.failed ? "bad" : "good");
            reason->setVisible(status.linkError);
            if (status.linkError) {
                const auto error = status.detail.section('\n', 1, 1);
                reason->setText(fontMetrics().elidedText(error, Qt::ElideRight, 320));
                reason->setToolTip(error);
            }
            if (!actions().contains(details)) {
                auto *command = actions().first();
                insertAction(command, details);
                insertAction(command, separator);
            }
        } else if (actions().contains(details)) {
            removeAction(details);
            removeAction(separator);
        }
        showFailures(status);
        if (isVisible()) {
            const QSize size = sizeHint();
            const QRect area = screen()->availableGeometry();
            setGeometry(qMin(bottom.x(), area.right() - size.width() + 1),
                        qMax(area.top(), bottom.y() - size.height() + 1), size.width(), size.height());
        }
    }

  private:
    void showFailures(const MasterHealth::Status &status) {
        if (listed == status.groupFailures && (listed.isEmpty() || enabled == status.enabled))
            return;
        const int offset = scroll->verticalScrollBar()->value();
        listed = status.groupFailures;
        enabled = status.enabled;
        if (listed.isEmpty()) {
            removeAction(issues);
            delete scroll->takeWidget();
        } else {
            auto *body = new QWidget;
            body->setBackgroundRole(QPalette::Base);
            auto *rows = new QGridLayout(body);
            rows->setContentsMargins(12, 8, 6, 10);
            rows->setHorizontalSpacing(14);
            rows->setVerticalSpacing(2);
            rows->setColumnStretch(0, 1);
            auto label = [body](const QString &text, const char *style) {
                auto *item = new QLabel(body);
                item->setObjectName(style);
                item->setTextFormat(Qt::PlainText);
                item->setText(text);
                return item;
            };
            const auto title = QString("异常分组  %1 / %2").arg(listed.size()).arg(enabled);
            rows->addWidget(label(title, "secondary"), 0, 0, 1, 2);
            int row = 1;
            for (const auto &issue : std::as_const(listed)) {
                rows->setRowMinimumHeight(row++, 6);
                auto *name = label(issue.name, "failureName");
                name->setWordWrap(true);
                rows->addWidget(name, row, 0);
                rows->addWidget(label(issue.reason, "failureReason"), row++, 1, Qt::AlignRight | Qt::AlignTop);
                const auto address = issue.count == 1 ? hex(issue.start)
                                                      : hex(issue.start) + " – " + hex(issue.start + issue.count - 1);
                const auto detail = QString("从站 %1   ·   FC%2   ·   %3")
                                        .arg(issue.unit)
                                        .arg(issue.fc, 2, 10, QLatin1Char('0'))
                                        .arg(address);
                rows->addWidget(label(detail, "secondary"), row++, 0, 1, 2);
            }
            body->ensurePolished();
            const int width = qMax(410, fontMetrics().horizontalAdvance("分") * 31);
            const int contentWidth = width - scroll->verticalScrollBar()->sizeHint().width();
            body->setFixedSize(contentWidth, rows->heightForWidth(contentWidth));
            scroll->setFixedSize(width, qMin(body->height(), 310));
            scroll->setWidget(body);
            scroll->verticalScrollBar()->setValue(isVisible() ? offset : 0);
            issues->setText(title);
            if (!actions().contains(issues))
                insertAction(separator, issues);
        }
    }
};

// Keep the page and role readable when a long device name or endpoint meets a narrow window.
class ContextButton final : public QToolButton {
  public:
    explicit ContextButton(QWidget *parent) : QToolButton(parent) {
        setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        setMinimumWidth(85);
    }
    void describe(const QString &name, const QString &page, const QString &endpoint) {
        device = name;
        location = page;
        address = endpoint;
        const auto full = name + page + endpoint;
        if (text() != full)
            setText(full);
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QStyleOptionToolButton option;
        initStyleOption(&option);
        // These actions belong to the right-click menu. Left click toggles the project rail.
        option.features.setFlag(QStyleOptionToolButton::HasMenu, false);
        QStylePainter painter(this);
        const auto fm = option.fontMetrics;
        const int space = qMax(0, width() - 24);
        if (fm.horizontalAdvance(option.text) > space) {
            const int available = space - fm.horizontalAdvance(location);
            const int nameWidth = qMax(0, available - qMin(available / 2, fm.horizontalAdvance(address)));
            const auto shortName = fm.elidedText(device, Qt::ElideRight, nameWidth);
            option.text =
                shortName + location +
                fm.elidedText(address, Qt::ElideMiddle, qMax(0, available - fm.horizontalAdvance(shortName)));
            option.text = fm.elidedText(option.text, Qt::ElideRight, space);
        }
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
    }

  private:
    QString device, location, address;
};
QPushButton *button(QString text, QLayout *layout, std::function<void()> fn, bool primary = false) {
    auto b = new QPushButton(text);
    b->setCursor(Qt::PointingHandCursor);
    if (primary)
        b->setObjectName("primary");
    layout->addWidget(b);
    QObject::connect(b, &QPushButton::clicked, b, std::move(fn));
    return b;
}
QLabel *label(QString text, QLayout *layout, QString style = "secondary") {
    auto w = new QLabel(text);
    w->setTextFormat(Qt::PlainText);
    w->setObjectName(style);
    layout->addWidget(w);
    return w;
}
QHBoxLayout *bar(QVBoxLayout *layout) {
    auto h = new QHBoxLayout;
    h->setSpacing(8);
    layout->addLayout(h);
    return h;
}
QString num(qint64 v) {
    return QLocale().toString(v);
}
} // namespace

Window::Window(QString path) : root(std::move(path)) {
    static const bool registered = (registerQuickUi(), true);
    Q_UNUSED(registered);
    pool.setMaxThreadCount(1);
    writerPool.setMaxThreadCount(1);
    setWindowTitle("ProbeStation · 砺台");
    setWindowFlag(Qt::FramelessWindowHint);
    resize(1360, 850);
    setMinimumSize(800, 520);
    ops = new Operations(this);
    projects = new Projects(this, root);
    build();
    QSettings settings(root + "/layout.ini", QSettings::IniFormat);
    theme(settings.value("dark", true).toBool());
    restoreGeometry(settings.value("geometry").toByteArray());
    rail = settings.value("ui/sidebar", true).toBool();
    railWidth = qBound(175, settings.value("ui/sidebarWidth", 228).toInt(), 430);
    connect(&flushTimer, &QTimer::timeout, this, &Window::flush);
    flushTimer.start(1000);
    saveNotice.setSingleShot(true);
    connect(&saveNotice, &QTimer::timeout, this, [this] {
        if (saving && failedBatches.isEmpty()) {
            RuntimeLog::event("history.slow");
            persistence->setText("历史保存中…");
            persistence->show();
        }
    });
    connect(&redraw, &QTimer::timeout, this, [this] {
        // Keep acquisition and storage running in the tray. Refresh the table on return.
        if (dirty && liveData && (!tray || !tray->inBackground())) {
            dirty = false;
            liveData->refresh();
            refreshFooter();
        }
    });
    redraw.start(100);
    auto boardTimer = new QTimer(this);
    connect(boardTimer, &QTimer::timeout, this, [this] {
        if (page == 1)
            refreshBoard();
    });
    boardTimer->start(200);
}
Window::~Window() {
    closing = true;
    for (auto c : connections)
        c->stop();
    writerPool.waitForDone();
    pool.waitForDone();
    // Destroy the QML tree before its context properties and native models.
    if (panels)
        panels->detach();
    // The side and bottom views share the workbench's QQmlEngine.
    delete experimentDock;
    delete historyDock;
    delete curveDock;
    delete railDock;
    delete takeCentralWidget();
}
bool Window::initialize(QString &error) {
    if (!config.open(root + "/profiles.sqlite", error))
        return false;
    history.open(root + "/history.duckdb", true);
    const auto profiles = config.devices(error);
    if (!error.isEmpty())
        return false;
    liveData = new Live(this);
    archive = new Archive(this);
    board = new Board(root, this, new Widgets(root, this));
    connect(board, &Board::previewChanged, this, &Window::refreshBoard);
    panels = new Panels(root, this);
    connect(panels, &Panels::writeRequested, this, &Window::writePoint);
    hmi = new Hmi(this);
    buildWorkspaceDocks();
    buildViewMenu();
    const int active = projects->restore(profiles);
    projects->attach();
    connect(panels, &Panels::changed, this, [this] {
        if (page == 1 && !panels->available() && !importingPanel)
            go(0);
        rebuildRows();
    });
    populate(active);
    if (!loadQuick(error))
        return false;
    ops->restoreServices();
    return true;
}

bool Window::loadQuick(QString &error) {
    surface = new QQuickWidget(this);
    auto context = surface->engine()->rootContext();
    context->setContextProperty("station", this);
    context->setContextProperty("projects", projects);
    context->setContextProperty("liveData", liveData);
    context->setContextProperty("archive", archive);
    context->setContextProperty("board", board);
    context->setContextProperty("panels", panels);
    context->setContextProperty("widgets", board->widgets());
    context->setContextProperty("hmi", hmi);
    setCentralWidget(surface);
    auto load = [this, &error](QQuickWidget *view, const QString &name, const QString &qml) {
        view->setObjectName(name);
        view->setResizeMode(QQuickWidget::SizeRootObjectToView);
        view->setClearColor(palette().color(QPalette::Window));
        view->setFocusPolicy(Qt::StrongFocus);
        view->setSource(QUrl("qrc:/ui/" + qml));
        if (view->status() == QQuickWidget::Ready)
            return true;
        error = "界面加载失败 · " + qml;
        for (const auto &issue : view->errors())
            error += "\n" + issue.toString();
        return false;
    };
    auto navigation = new QQuickWidget(surface->engine(), railDock);
    auto plot = new QQuickWidget(surface->engine(), curveDock);
    auto historyPlot = new QQuickWidget(surface->engine(), historyDock);
    auto experimentPlot = new QQuickWidget(surface->engine(), experimentDock);
    experimentDock->setWidget(experimentPlot);
    experimentPlot->setMinimumSize(420, 228);
    railDock->setWidget(navigation);
    curveDock->setWidget(plot);
    plot->setMinimumHeight(128);
    historyDock->setWidget(historyPlot);
    historyPlot->setMinimumHeight(128);
    if (!load(surface, "workbench", "Main.qml") || !load(navigation, "projectRail", "ProjectRail.qml") ||
        !load(plot, "liveCurveView", "LiveCurve.qml") ||
        !load(historyPlot, "historyCurveView", "HistoryCurve.qml") ||
        !load(experimentPlot, "experimentCurveView", "ExperimentCurve.qml"))
        return false;

    QSettings layout(root + "/layout.ini", QSettings::IniFormat);
    experimentDockSized = layout.value("experimentDockSized", false).toBool();
    historyDockSized = layout.value("historyDockSized", false).toBool();
    restoreState(layout.value("docks").toByteArray());
    defaultWorkspace = workspaceView();
    workspaceTimer.setSingleShot(true);
    workspaceTimer.setInterval(200);
    connect(&workspaceTimer, &QTimer::timeout, this, &Window::saveWorkspace);
    for (auto dock : {logDock, aiDock, curveDock, historyDock, experimentDock}) {
        connect(dock, &QDockWidget::topLevelChanged, this, &Window::scheduleWorkspace);
        connect(dock, &QDockWidget::dockLocationChanged, this, &Window::scheduleWorkspace);
    }
    for (auto dock : {logDock, aiDock}) {
        dock->installEventFilter(this);
        connect(dock->toggleViewAction(), &QAction::toggled, this, &Window::scheduleWorkspace);
    }
    connect(pause, &QCheckBox::toggled, this, &Window::scheduleWorkspace);
    connect(statsButton, &QToolButton::toggled, this, &Window::scheduleWorkspace);
    restoringWorkspace = false;
    if (selected)
        restoreWorkspace();
    // Leave the entire left edge to the project tree, including the space next to bottom docks.
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);
    syncWorkspaceDocks();
    connect(this, &Window::selectionChanged, this, &Window::syncWorkspaceDocks);
    connect(this, &Window::pageChanged, this, &Window::syncWorkspaceDocks);
    connect(this, &Window::sidebarChanged, this, &Window::syncWorkspaceDocks);
    connect(this, &Window::presentationChanged, this, &Window::syncWorkspaceDocks);
    connect(liveData, &Live::plotVisibleChanged, this, &Window::syncWorkspaceDocks);
    connect(archive, &Archive::plotVisibleChanged, this, &Window::syncWorkspaceDocks);
    connect(archive, &Archive::comparisonVisibleChanged, this, &Window::syncWorkspaceDocks);
    connect(archive, &Archive::recordsChanged, this, &Window::syncWorkspaceDocks);
    return true;
}
void Window::theme(bool night) {
    dark = night;
    QPalette p;
    const QColor bg(night ? "#191919" : "#f7f8fa"), base(night ? "#212121" : "#ffffff"),
        fg(night ? "#ededed" : "#202328");
    p.setColor(QPalette::Window, bg);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, night ? "#262626" : "#f8fafc");
    p.setColor(QPalette::Text, fg);
    p.setColor(QPalette::WindowText, fg);
    p.setColor(QPalette::Button, base);
    p.setColor(QPalette::ButtonText, fg);
    p.setColor(QPalette::Midlight, night ? "#353535" : "#e4e8ee");
    p.setColor(QPalette::Highlight, night ? "#414b59" : "#dceaff");
    p.setColor(QPalette::HighlightedText, fg);
    p.setColor(QPalette::PlaceholderText, night ? "#999999" : "#717983");
    p.setColor(QPalette::ToolTipBase, base);
    p.setColor(QPalette::ToolTipText, fg);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, night ? "#777777" : "#a0a4aa");
    qApp->setPalette(p);
    qApp->setStyleSheet(QString(R"(
        QWidget { font-family:"Microsoft YaHei UI","Segoe UI"; font-size:13px; }
        QMainWindow::separator { width:5px; height:5px; background:%1; }
        QLabel#dockTitle, QLabel#failureName { font-weight:600; }
        QLabel#failureReason { color:%7; font-size:12px; }
        QLabel#curveCount, QLabel#historyCurveCount { color:%4; background:%2; border:1px solid %3; border-radius:8px; padding:1px 7px; font-size:11px; }
        QLabel#curveHint { color:%4; font-size:11px; }
        QWidget#curveTools QToolButton { color:%4; background:transparent; border:1px solid transparent; padding:4px 8px; border-radius:6px; font-size:12px; }
        QWidget#curveTools QToolButton#liveWindow { background:%2; border:1px solid %3; color:%6; padding:4px 21px 4px 9px; }
        QWidget#curveTools QToolButton#liveMore { padding-right:20px; }
        QWidget#curveTools QToolButton::menu-indicator { subcontrol-position: center right; right:4px; }
        QWidget#curveTools QToolButton:hover:enabled { background:%5; color:%6; }
        QWidget#curveTools QToolButton:checked { background:%5; color:%6; border-color:%3; }
        QMainWindow::separator:hover { background:#548ddd; }
        QLabel#title { font-size:21px; font-weight:700; }
        QLabel#secondary { color:%4; font-size:12px; }
        QLabel#alarm { color:#eb6258; font-weight:600; }
        QPushButton, QComboBox, QLineEdit, QSpinBox, QDateTimeEdit { background:%2; border:1px solid %3; border-radius:7px; padding:6px 9px; min-height:17px; }
        QPushButton:hover:enabled { background:%5; }
        QPushButton#primary { font-weight:600; padding:6px 14px; min-width:34px; }
        QPushButton#primary:enabled { background:%6; color:%1; }
        QPushButton#primary:hover:enabled { border-color:#64a6f5; }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color:#548ddd; }
        QTreeWidget,QTableView,QListWidget,QPlainTextEdit,QTextEdit { border:1px solid %3; border-radius:9px; padding:3px; outline:none; }
        QTreeWidget::item { min-height:34px; padding:3px; }
        QListWidget::item { padding:11px 9px; border-radius:7px; }
        QListWidget::item:hover:!selected { background:%5; }
        QHeaderView::section { border:0; background:%1; color:%4; padding:8px; font-weight:500; }
        QTabWidget::pane { border:0; border-top:1px solid %3; }
        QTabBar::tab { color:%4; padding:11px 16px; border-bottom:2px solid transparent; }
        QTabBar::tab:selected { color:%6; border-bottom-color:%6; font-weight:600; }
        QStatusBar { background:%1; border-top:1px solid %3; color:%4; padding:0 6px; }
        QStatusBar::item { border:0; }
        QToolButton#footerItem { border:0; background:transparent; padding:4px 9px; color:%4; font-size:12px; }
        QToolButton#footerItem:hover { background:%5; color:%6; border-radius:5px; }
        QSplitter::handle { background:%3; height:3px; }
        QToolTip { color:%6; background:%2; border:1px solid %3; }
        QWidget#stationTitleBar { background:%1; border-bottom:1px solid %3; }
        QMenuBar { background:transparent; border:0; padding:0; spacing:2px; }
        QMenuBar::item { background:transparent; border-radius:5px; padding:5px 11px; }
        QMenuBar::item:selected, QMenuBar::item:pressed { background:%5; }
        QMenu { padding:4px; background:%2; border:1px solid %3; }
        QMenu::item { padding:7px 24px; } QMenu::item:selected { background:%5; }
    )")
                            .arg(bg.name(), base.name(), night ? "#393939" : "#dce0e6",
                                 night ? "#b0b0b0" : "#596575", night ? "#343434" : "#ebeff4", fg.name(),
                                 night ? "#ff7771" : "#b42318"));
    // Keep both status controls stationary while a port reopens or a group fails.
    linkStatus->ensurePolished();
    linkStatus->setMinimumWidth(linkStatus->fontMetrics().horizontalAdvance("●  Modbus 帧校验失败  ▲") + 24);
    warningStatus->ensurePolished();
    warningStatus->setMinimumWidth(warningStatus->fontMetrics().horizontalAdvance("告警  888") + 30);
    for (auto view : findChildren<QQuickWidget *>()) {
        view->setClearColor(bg);
        if (auto rootItem = view->rootObject())
            for (auto item : rootItem->findChildren<Plot *>())
                item->update();
    }
    emit themeChanged();
}
void Window::build() {
    auto header = new TitleBar(this);
    setMenuWidget(header);
    auto menus = header->menus;
    auto file = menus->addMenu("文件");
    viewMenu = menus->addMenu("视图");
    viewMenu->setObjectName("viewMenu");
    file->setObjectName("fileMenu");
    file->addAction("新建工程…", QKeySequence::New, this, [this] { action("add"); });
    file->addAction("新建模拟工程…", this, [this] {
        if (finishDraft())
            projects->create(Device::example(), false);
    });
    file->addAction("打开工程…", QKeySequence::Open, projects, &Projects::open);
    auto recent = file->addMenu("最近打开的工程");
    recent->setObjectName("recentProjects");
    connect(recent, &QMenu::aboutToShow, this, [this, recent] {
        recent->clear();
        for (const auto &path : projects->recent()) {
            const auto label = fontMetrics().elidedText(QDir::toNativeSeparators(path), Qt::ElideMiddle, 490);
            auto entry = recent->addAction(QString(label).replace("&", "&&"), this, [this, path] {
                if (!openProject(path) && !projects->error().isEmpty())
                    QMessageBox::warning(this, "工程未打开", projects->error());
            });
            entry->setToolTip(QDir::toNativeSeparators(path));
        }
    });
    file->addSeparator();
    auto save = file->addAction("保存工程", QKeySequence::Save, projects, [this] { projects->save(false); });
    auto saveAs = file->addAction("工程另存为…", QKeySequence("Ctrl+Shift+S"), projects,
                                  [this] { projects->save(true); });
    auto settings = file->addAction("工程设置…", this, &Window::projectSettings);
    auto closeProject =
        file->addAction("关闭当前工程", QKeySequence::Close, projects, &Projects::closeCurrent);
    closeProject->setShortcuts({QKeySequence("Ctrl+W"), QKeySequence("Ctrl+F4")});
    auto openFolder = file->addAction("打开工程文件夹", this, [this] { openProjectFolder(selected); });
    auto updateMenu = [this, recent, save, saveAs, settings, closeProject, openFolder] {
        openFolder->setEnabled(selected > 0 && !projects->path().isEmpty());
        recent->setEnabled(!projects->recent().isEmpty());
        for (auto item : {save, saveAs, settings, closeProject})
            item->setEnabled(selected > 0);
    };
    connect(projects, &Projects::changed, this, updateMenu);
    connect(this, &Window::selectionChanged, this, updateMenu);
    updateMenu();
    file->addSeparator();
    auto exchange = file->addMenu("导入与导出");
    exchange->addAction("导入点位表或 MBP…", this, [this] {
        if (finishDraft())
            pointFile(false);
    });
    exchange->addAction("导出 Excel 点位表…", this, [this] { pointFile(true); });
    exchange->addSeparator();
    exchange->addAction("导入设备配置…", this, [this] { action("import"); });
    exchange->addAction("导出设备配置…", this, [this] { action("export"); });
    auto backup = file->addMenu("数据备份");
    backup->addAction("备份工程数据", this, &Window::backupProject);
    backup->addAction("从备份打开副本…", this, &Window::restoreBackup);
    auto timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &Window::maintenance);
    timer->start(3600000);
    QTimer::singleShot(3000, this, &Window::maintenance);
    file->addAction("打开数据目录", this, [this] { action("folder"); });
    file->addSeparator();
    auto quit = file->addAction("退出", QKeySequence::Quit, this, [this] {
        if (tray)
            tray->quit();
        else
            close();
    });
    quit->setObjectName("exitApplication");
    new QShortcut(QKeySequence("Ctrl+1"), this, [this] { go(1); });
    auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setEnabled(false);
    connect(this, &Window::presentationChanged, escape,
            [this, escape] { escape->setEnabled(isFullScreen()); });
    connect(escape, &QShortcut::activated, this, [this] {
        if (isFullScreen())
            toggleFullScreen();
    });
    logDock = createPanelDock(this, "通信诊断", "diagnostics");
    auto body = new QWidget;
    auto box = new QVBoxLayout(body);
    auto h = bar(box);
    pause = new QCheckBox("暂停显示");
    h->addWidget(pause);
    statsButton = new QToolButton;
    statsButton->setObjectName("showPollStats");
    pause->setObjectName("pauseDiagnostics");
    statsButton->setText("轮询统计");
    statsButton->setCheckable(true);
    statsButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    statsButton->setArrowType(Qt::RightArrow);
    h->addWidget(statsButton);
    auto statsNote = label("", h, "secondary");
    auto pollRows = new QTableWidget(0, 6);
    pollRows->setObjectName("pollStats");
    pollRows->setHorizontalHeaderLabels({"分组", "轮询次数", "成功次数", "重试帧", "平均周期", "平均响应"});
    pollRows->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    pollRows->verticalHeader()->hide();
    pollRows->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pollRows->setMaximumHeight(162);
    pollRows->hide();
    box->addWidget(pollRows);
    auto refreshStats = [this, statsNote, pollRows] {
        if (!statsButton->isChecked()) {
            statsNote->clear();
            pollRows->hide();
            return;
        }
        const auto channel = connections.value(selected);
        if (!channel || devices[selected].slave || devices[selected].transport == "demo") {
            statsNote->setText("启动 TCP 或 RTU 主站采集后可查看");
            pollRows->hide();
            return;
        }
        const auto &device = devices[selected];
        const auto stats = channel->pollStats();
        const auto groups = stats["groups"].toArray();
        statsNote->setText(QString("%1  ·  读取用时占比 %2%")
                               .arg(device.pollMode == "step" ? "逐组步进" : "整轮扫描")
                               .arg(stats["readLoadPercent"].toDouble(), 0, 'f', 1));
        pollRows->setRowCount(groups.size());
        auto ms = [](QJsonValue v) {
            return v.isDouble() ? QString::number(v.toDouble(), 'f', 1) + " ms" : QString("—");
        };
        for (const auto &value : groups) {
            auto g = value.toObject();
            int i = g["index"].toInt();
            if (i < 0 || i >= device.groups.size())
                continue;
            QStringList values{device.groups[i].name + (channel->paused(i) ? " · 暂停" : ""),
                               num(g["polls"].toInteger()),
                               num(g["successes"].toInteger()),
                               num(g["retries"].toInteger()),
                               ms(g["meanPeriodMs"]),
                               ms(g["meanResponseMs"])};
            for (int j = 0; j < values.size(); ++j) {
                auto item = pollRows->item(i, j);
                if (!item) {
                    item = new QTableWidgetItem;
                    item->setTextAlignment(j ? Qt::AlignCenter : Qt::AlignLeft | Qt::AlignVCenter);
                    pollRows->setItem(i, j, item);
                }
                item->setText(values[j]);
            }
        }
        pollRows->show();
    };
    auto statsTimer = new QTimer(statsButton);
    statsTimer->setInterval(1000);
    connect(statsTimer, &QTimer::timeout, this, refreshStats);
    auto scheduleStats = [this, statsTimer, refreshStats] {
        statsButton->setArrowType(statsButton->isChecked() ? Qt::DownArrow : Qt::RightArrow);
        if (statsButton->isChecked() && statsButton->isVisible())
            statsTimer->start();
        else
            statsTimer->stop();
        refreshStats();
    };
    connect(statsButton, &QToolButton::toggled, this, scheduleStats);
    connect(logDock, &QDockWidget::visibilityChanged, this, scheduleStats);
    h->addStretch();
    button("导出报文", h, [this] {
        auto path = QFileDialog::getSaveFileName(this, "导出当前通信诊断", "frames.txt", "文本 (*.txt)");
        if (path.isEmpty())
            return;
        if (!path.endsWith(".txt", Qt::CaseInsensitive)) {
            notify("请选择文本文件", true);
            return;
        }
        auto content = diagnostics->toPlainText().toUtf8();
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(content) != content.size() || !f.commit())
            notify("无法导出报文", true);
        else
            notify("报文已保存");
    });
    button("清空", h, [this] {
        diagnostics->clear();
        logs.remove(selected);
    });
    diagnostics = new QPlainTextEdit;
    diagnostics->setMinimumHeight(38);
    diagnostics->setReadOnly(true);
    diagnostics->setMaximumBlockCount(500);
    box->addWidget(diagnostics);
    logDock->setWidget(body);
    logDock->setAllowedAreas(Qt::BottomDockWidgetArea);
    logDock->hide();
    aiDock = createPanelDock(this, "AI 助手", "assistant");
    auto snapshot = [this] {
        if (!selected || latest.value(selected).isEmpty())
            return QString();
        QString text = "设备 " + devices.value(selected).name + " #" + QString::number(selected) + " · " +
                       states.value(selected, "停止") + " · 本地时间";
        for (const auto &r : std::as_const(latest[selected])) {
            text += "\n" + clockText(r.time, true) + "  S" + QString::number(r.unit) + " FC" +
                    QString::number(r.fc) + " " + hex(r.address) + "  " + r.name + "  原始值 " + r.raw +
                    "  物理值 " + (r.valid ? r.display : "无效") + "  " + r.alarm;
        }
        return text;
    };
    auto panel = new Assistant(root + "/layout.ini", snapshot, aiDock);
    aiDock->setWidget(panel);
    ops->attach(panel);
    addDockWidget(Qt::RightDockWidgetArea, aiDock);
    aiDock->hide();
    auto assistantAction = aiDock->toggleViewAction();
    assistantAction->setShortcut(QKeySequence("Ctrl+J"));
    menus->addAction(assistantAction);
    settingsMenu = new QMenu("软件设置", this);
    settingsMenu->setObjectName("settingsMenu");
    auto night = settingsMenu->addAction("深色模式", this, &Window::theme);
    night->setCheckable(true);
    connect(this, &Window::themeChanged, night, [this, night] { night->setChecked(dark); });
    settingsMenu->addAction("重置布局", this, [this] {
        if (curveDock) {
            enlargeCurve->setChecked(false);
            curveDock->setFloating(false);
            historyDock->setFloating(false);
            historyDockSized = false;
            experimentDock->setFloating(false);
            experimentDockSized = false;
        }
        setSideWidth(228);
        setSidebar(true);
        logDock->hide();
        aiDock->hide();
        syncWorkspaceDocks();
        scheduleWorkspace();
    });
    settingsMenu->addSeparator();
    auto aiSettings = settingsMenu->addAction("AI 助手设置…", panel, &Assistant::configure);
    connect(settingsMenu, &QMenu::aboutToShow, panel,
            [panel, aiSettings] { aiSettings->setEnabled(panel->canConfigure()); });
    settingsMenu->addAction("API 和 MCP 服务…", ops, &Operations::configure);
    settingsMenu->addAction("自动备份和数据保留…", this, &Window::maintenanceSettings);
    settingsMenu->addSeparator();
    settingsMenu->addAction("打开运行日志目录", this, [this] {
        const auto path = RuntimeLog::folder(root);
        if (!QDir().mkpath(path) || !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            notify("无法打开运行日志目录 · " + path);
    });
    settingsMenu->addAction("打开应用设置目录", this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(root));
    });
    new QShortcut(QKeySequence("Ctrl+,"), this, [this] { action("settings"); });

    auto footer = statusBar();
    footer->setSizeGripEnabled(false);
    footer->setFixedHeight(32);
    auto part = [&](QString title, QString hint) {
        auto b = new QToolButton(footer);
        b->setAutoRaise(true);
        b->setText(title);
        b->setToolTip(hint);
        b->setCursor(Qt::PointingHandCursor);
        b->setObjectName("footerItem");
        footer->addPermanentWidget(b);
        return b;
    };
    contextStatus = new ContextButton(footer);
    contextStatus->setObjectName("footerItem");
    contextStatus->setAutoRaise(true);
    contextStatus->setCursor(Qt::PointingHandCursor);
    footer->addWidget(contextStatus);
    connect(contextStatus, &QToolButton::clicked, this, &Window::toggleProjectNavigation);
    contextStatus->setContextMenuPolicy(Qt::ActionsContextMenu);
    contextStatus->addAction("历史数据", this, [this] { go(2); });
    contextStatus->addAction("数据管理", this, [this] { go(4); });
    connect(this, &Window::pageChanged, this, &Window::refreshFooter);
    connect(this, &Window::selectionChanged, footer, &QStatusBar::clearMessage);
    connect(this, &Window::pageChanged, footer, &QStatusBar::clearMessage);
    connect(projects, &Projects::changed, this, &Window::refreshFooter);
    linkStatus = part("●  未选择设备", "设备操作");
    linkStatus->setAccessibleName("通信状态");
    warningStatus = part("告警  0", "查看实时告警");
    connect(footer, &QStatusBar::messageChanged, this,
            [this](const QString &message) { contextStatus->setVisible(selected && message.isEmpty()); });
    persistence = part({}, "打开数据管理");
    persistence->hide();
    networkStatus = part("REST · MCP  关闭", "配置 REST、WebSocket 和 MCP 服务");
    auto commands = new DeviceMenu(linkStatus);
    auto edit = commands->addAction("通信设置…", this,
                                    [this] { action(isArchived() ? "archive" : "communication"); });
    commands->addAction("通信诊断", this, [this] {
        logDock->show();
        logDock->raise();
    });
    const auto syncMenu = [this, commands, edit] {
        auto *channel = connections.value(selected);
        commands->sync(channel ? channel->masterStatus() : MasterHealth::Status{},
                       channel && devices.value(selected).transport == "rtu", dark);
        edit->setText(isArchived() ? "恢复工程" : "通信设置…");
        edit->setEnabled(selected && !busy);
    };
    connect(this, &Window::selectionChanged, commands, &QMenu::close);
    connect(this, &Window::stateChanged, commands, [commands, syncMenu] {
        if (commands->isVisible())
            syncMenu();
    });
    connect(linkStatus, &QToolButton::clicked, this, [this, commands, syncMenu] {
        syncMenu();
        commands->popup(linkStatus->mapToGlobal(QPoint(0, -commands->sizeHint().height() - 3)));
    });
    connect(warningStatus, &QToolButton::clicked, this, [this] {
        if (selected) {
            go(0);
            liveData->showAlarms();
        }
    });
    connect(persistence, &QToolButton::clicked, this, [this] {
        if (selected)
            go(4);
        else
            maintenanceSettings();
    });
    connect(networkStatus, &QToolButton::clicked, ops, &Operations::configure);
}

void Window::buildWorkspaceDocks() {
    railDock = new QDockWidget(this);
    railDock->setObjectName("projectRailDock");
    railDock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    railDock->setAllowedAreas(Qt::LeftDockWidgetArea);
    railDock->setMinimumWidth(175);
    railDock->setMaximumWidth(430);
    auto noTitle = new QWidget(railDock);
    noTitle->setFixedHeight(0);
    railDock->setTitleBarWidget(noTitle);
    railDock->toggleViewAction()->setVisible(false);
    addDockWidget(Qt::LeftDockWidgetArea, railDock);
    railDock->hide();
    railDock->installEventFilter(this);

    auto tools = new CurveTools("curveCount");
    auto physical = tools->tool("curvePhysical", "物理值");
    auto raw = tools->tool("curveRaw", "原始值");
    for (auto button : {physical, raw}) {
        button->setCheckable(true);
        button->setAutoExclusive(true);
    }
    connect(physical, &QToolButton::clicked, this, [this] { liveData->setUseRaw(false); });
    connect(raw, &QToolButton::clicked, this, [this] { liveData->setUseRaw(true); });
    auto window = tools->tool("liveWindow", {});
    setupLiveWindow(window, liveData);
    tools->addControls("live", [this] { return liveData->currentPlot(); });
    auto clear = tools->tool("clearLive", "清空");
    connect(clear, &QToolButton::clicked, liveData, &Live::clearCurves);
    enlargeCurve = tools->tool("enlargeLive", "放大曲线");
    enlargeCurve->setCheckable(true);
    tools->makeResponsive(window, physical, raw, clear, enlargeCurve);
    connect(enlargeCurve, &QToolButton::toggled, this, &Window::expandCurve);
    auto refresh = [this, tools, clear, physical, raw] {
        tools->setCount(liveData->traceCount());
        clear->setEnabled(liveData->traceCount() > 0);
        (liveData->useRaw() ? raw : physical)->setChecked(true);
    };
    connect(liveData, &Live::curvesChanged, tools, refresh);
    refresh();

    auto historyTools = new CurveTools("historyCurveCount");
    historyTools->addControls("history", [this] { return archive->historyPlot(); });
    auto refreshHistory = [this, historyTools] { historyTools->setCount(archive->historyCurveCount()); };
    connect(archive, &Archive::previewChanged, historyTools, refreshHistory);
    refreshHistory();

    curveDock = createPanelDock(this, "实时曲线", "liveCurveDock", tools);
    historyDock = createPanelDock(this, "历史趋势曲线", "historyCurveDock", historyTools);
    experimentDock = createPanelDock(this, "实验曲线", "experimentCurveDock");
    for (auto dock : {curveDock, historyDock, experimentDock}) {
        dock->setAllowedAreas(Qt::BottomDockWidgetArea);
        dock->toggleViewAction()->setVisible(false);
        dock->installEventFilter(this);
        connect(dock, &QDockWidget::topLevelChanged, dock, [dock](bool floating) {
            if (floating)
                dock->resize(qMax(540, dock->width()), qMax(320, dock->height()));
        });
    }
    addDockWidget(Qt::BottomDockWidgetArea, curveDock);
    splitDockWidget(curveDock, historyDock, Qt::Vertical);
    splitDockWidget(historyDock, experimentDock, Qt::Vertical);
    splitDockWidget(experimentDock, logDock, Qt::Vertical);
    experimentDock->hide();
    curveDock->hide();
    historyDock->hide();
    logDock->hide();
    connect(liveData, &Live::deviceReset, this, [this] { enlargeCurve->setChecked(false); });
    connect(curveDock, &QDockWidget::topLevelChanged, this, [this] {
        enlargeCurve->setChecked(false);
        enlargeCurve->setText("放大曲线");
    });
    connect(curveDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible)
            liveData->refresh();
    });
}

QJsonObject Window::workspaceView() const {
    return {{"sidebar", rail},
            {"sidebarWidth", railWidth},
            {"historyDockSized", historyDockSized},
            {"experimentDockSized", experimentDockSized},
            {"pauseDiagnostics", pause->isChecked()},
            {"pollStats", statsButton->isChecked()},
            {"docks", QString::fromLatin1(saveState().toBase64())}};
}
void Window::scheduleWorkspace() {
    if (selected && !restoringWorkspace && !closing && !isFullScreen() && !normalCurveHeight)
        workspaceTimer.start();
}
void Window::saveWorkspace() {
    workspaceTimer.stop();
    if (selected && !restoringWorkspace && !closing && !isFullScreen() && !normalCurveHeight)
        projects->updateView("workspace", workspaceView());
}
void Window::restoreWorkspace() {
    QScopedValueRollback<bool> guard(restoringWorkspace, true);
    auto state = projects->viewsFor(selected)["workspace"].toObject();
    if (state.isEmpty())
        state = defaultWorkspace;
    const auto docks = QByteArray::fromBase64(state["docks"].toString().toLatin1());
    if (docks.isEmpty() || !restoreState(docks))
        restoreState(QByteArray::fromBase64(defaultWorkspace["docks"].toString().toLatin1()));
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);
    historyDockSized = state["historyDockSized"].toBool();
    experimentDockSized = state["experimentDockSized"].toBool();
    setSidebar(state["sidebar"].toBool(true));
    setSideWidth(state["sidebarWidth"].toInt(228));
    pause->setChecked(state["pauseDiagnostics"].toBool());
    statsButton->setChecked(state["pollStats"].toBool());
    syncWorkspaceDocks();
}
void Window::syncWorkspaceDocks() {
    const bool showRail = selected && rail && !isFullScreen();
    const bool showCurve = selected && page == 0 && liveData->plotVisible() && !isFullScreen();
    if (!showCurve)
        enlargeCurve->setChecked(false);
    // The history query controls wrap on narrow screens. Reserve space for the table below them.
    const int minimum = page == 2 ? 300 : (page == 0 && !normalCurveHeight ? liveTableMinimum : 0);
    surface->setMinimumHeight(page == 3 ? 172 : minimum);
    curveDock->setVisible(showCurve);
    const bool showHistory = selected && page == 2 && archive->plotVisible() && !isFullScreen();
    historyDock->setVisible(showHistory);
    if (showHistory && !historyDockSized && !historyDock->isFloating()) {
        resizeDocks({historyDock}, {qBound(170, height() / 3, 320)}, Qt::Vertical);
        historyDockSized = true;
    }
    const bool showExperiments = selected && page == 3 && archive->selectedRecord() >= 0 &&
                                 archive->comparisonVisible() && !isFullScreen();
    experimentDock->setVisible(showExperiments);
    if (showExperiments && !experimentDockSized && !experimentDock->isFloating()) {
        resizeDocks({experimentDock}, {qMax(255, height() * 3 / 5)}, Qt::Vertical);
        experimentDockSized = true;
    }
    if (showRail && railDock->isHidden()) {
        const int width = railWidth;
        railDock->show();
        resizeDocks({railDock}, {width}, Qt::Horizontal);
    } else if (!showRail) {
        railDock->hide();
    }
}

void Window::expandCurve(bool expanded) {
    enlargeCurve->setText(expanded ? "恢复" : "放大曲线");
    if (!expanded && normalCurveHeight > 0) {
        surface->setMinimumHeight(liveTableMinimum);
        if (!curveDock->isFloating())
            resizeDocks({curveDock}, {normalCurveHeight}, Qt::Vertical);
        normalCurveHeight = 0;
    } else if (curveDock->isFloating()) {
        if (expanded)
            curveDock->showMaximized();
        else if (curveDock->isMaximized())
            curveDock->showNormal();
    } else if (expanded) {
        normalCurveHeight = curveDock->height();
        surface->setMinimumHeight(0);
        resizeDocks({curveDock}, {normalCurveHeight + surface->height()}, Qt::Vertical);
    }
}

bool Window::eventFilter(QObject *watched, QEvent *event) {
    // Dragging separators or floating windows changes the workspace. Page changes,
    // tray hiding and automatic first-show sizing do not constitute user edits.
    if ((event->type() == QEvent::Resize || event->type() == QEvent::Move) &&
        (QApplication::mouseButtons() & Qt::LeftButton) &&
        (watched == curveDock || watched == historyDock || watched == experimentDock || watched == logDock ||
         watched == aiDock || watched == railDock))
        scheduleWorkspace();
    if (!closing && watched == experimentDock && event->type() == QEvent::Close)
        archive->setComparisonVisible(false);
    if (!closing && (watched == curveDock || watched == historyDock)) {
        auto dock = static_cast<QDockWidget *>(watched);
        if (event->type() == QEvent::Close) {
            // Switching pages only hides the dock and must not overwrite the user preference.
            if (dock == historyDock)
                archive->setPlotVisible(false);
            else
                liveData->setPlotVisible(false);
        }
        if (event->type() == QEvent::Resize)
            dock->findChild<QLabel *>("curveHint")
                ->setVisible(dock->width() > (dock == historyDock ? 760 : 1060));
    } else if (watched == railDock && event->type() == QEvent::Resize && railDock->isVisible()) {
        if (railWidth != railDock->width()) {
            railWidth = railDock->width();
            emit widthChanged();
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void Window::buildViewMenu() {
    // Keep actions alive across navigation so that shortcuts and checked states stay in sync.
    auto onPage = [this](int index, const QList<QAction *> &items) {
        auto refresh = [this, index, items] {
            for (auto item : items)
                item->setVisible(selected && page == index);
        };
        connect(this, &Window::selectionChanged, viewMenu, refresh);
        connect(this, &Window::pageChanged, viewMenu, refresh);
        refresh();
    };
    buildHmiMenu(viewMenu);
    auto full = viewMenu->addAction("全屏", QKeySequence(Qt::Key_F11), this, &Window::toggleFullScreen);
    connect(board, &Board::layoutChanged, full, [this, full] { full->setEnabled(!board->editing()); });
    onPage(1, viewMenu->actions());

    auto curve = viewMenu->addAction("实时曲线", liveData, &Live::setPlotVisible);
    curve->setObjectName("toggleLivePlot");
    auto raw = viewMenu->addAction("曲线使用原始值", liveData, &Live::setUseRaw);
    auto alarms = viewMenu->addAction("仅显示告警点位", liveData, &Live::setOnlyAlarms);
    auto selectedPoints = viewMenu->addAction("仅显示已选点位", liveData, &Live::setOnlySelected);
    selectedPoints->setObjectName("toggleOnlySelected");
    auto fold = viewMenu->addAction("折叠全部分组", this, [this] { liveData->foldAll(!liveData->allFolded()); });
    for (auto item : {curve, raw, alarms, selectedPoints})
        item->setCheckable(true);
    auto syncLive = [this, curve, raw, alarms, selectedPoints, fold] {
        curve->setChecked(liveData->plotVisible());
        raw->setEnabled(liveData->plotVisible());
        raw->setChecked(liveData->useRaw());
        alarms->setChecked(liveData->onlyAlarms());
        selectedPoints->setChecked(liveData->onlySelected());
        fold->setText(liveData->allFolded() ? "展开全部分组" : "折叠全部分组");
    };
    connect(liveData, &Live::plotVisibleChanged, viewMenu, syncLive);
    connect(liveData, &Live::curvesChanged, viewMenu, syncLive);
    connect(liveData, &Live::filterChanged, viewMenu, syncLive);
    connect(liveData, &Live::foldChanged, viewMenu, syncLive);
    onPage(0, {curve, raw, alarms, selectedPoints, fold});

    auto historyCurve = viewMenu->addAction("历史趋势曲线", archive, &Archive::setPlotVisible);
    historyCurve->setObjectName("toggleHistoryPlot");
    historyCurve->setCheckable(true);
    auto historyRaw = viewMenu->addAction("历史数据使用原始值", archive, &Archive::setRaw);
    historyRaw->setCheckable(true);
    auto historyZoom = viewMenu->addAction("重置历史曲线缩放", archive, &Archive::resetHistoryZoom);
    auto syncHistory = [this, historyCurve, historyRaw, historyZoom] {
        historyCurve->setChecked(archive->plotVisible());
        historyRaw->setChecked(archive->raw());
        historyZoom->setEnabled(archive->plotVisible() && archive->hasData() && !archive->querying());
    };
    connect(archive, &Archive::plotVisibleChanged, viewMenu, syncHistory);
    connect(archive, &Archive::previewChanged, viewMenu, syncHistory);
    syncHistory();
    onPage(2, {historyCurve, historyRaw, historyZoom});
    auto records = viewMenu->addAction("刷新实验列表", archive, &Archive::loadExperiments);
    auto comparison = viewMenu->addAction("实验曲线", archive, &Archive::setComparisonVisible);
    comparison->setObjectName("toggleExperimentPlot");
    comparison->setCheckable(true);
    auto syncComparison = [this, comparison] {
        comparison->setChecked(archive->comparisonVisible());
        comparison->setEnabled(archive->selectedRecord() >= 0);
    };
    connect(archive, &Archive::comparisonVisibleChanged, viewMenu, syncComparison);
    connect(archive, &Archive::recordsChanged, viewMenu, syncComparison);
    syncComparison();
    auto compareZoom = viewMenu->addAction("重置对比曲线缩放", archive, &Archive::resetComparisonZoom);
    connect(viewMenu, &QMenu::aboutToShow, compareZoom,
            [this, compareZoom] { compareZoom->setEnabled(archive->selectedRecord() >= 0); });
    onPage(3, {records, comparison, compareZoom});
    onPage(4, {viewMenu->addAction("刷新存储统计", archive, &Archive::info),
               viewMenu->addAction("打开数据目录", this, [this] { action("folder"); })});
    onPage(5, {viewMenu->addAction("刷新固件列表", this, &Window::firmwareLibraryChanged)});

    viewMenu->addSeparator();
    auto sidebar = viewMenu->addAction("工程栏", QKeySequence("Ctrl+B"), this, &Window::setSidebar);
    sidebar->setObjectName("toggleSidebar");
    sidebar->setCheckable(true);
    auto syncSidebar = [this, sidebar] {
        sidebar->setEnabled(selected && !isFullScreen());
        sidebar->setChecked(selected && rail && !isFullScreen());
    };
    connect(this, &Window::sidebarChanged, sidebar, syncSidebar);
    connect(this, &Window::selectionChanged, sidebar, syncSidebar);
    connect(this, &Window::presentationChanged, sidebar, syncSidebar);
    viewMenu->addAction(logDock->toggleViewAction());
}

void Window::showHmiSwitcher(QPointF position) {
    if (selected && page == 1 && panels->available() && !board->editing() && !isFullScreen())
        hmiSwitcher->popup(surface->mapToGlobal(position.toPoint()));
}

void Window::populateHmiSwitcher() {
    // Both the workspace button and View open this same menu. Panel zero hosts
    // the component pages, so list those pages directly instead of its placeholder.
    hmiSwitcher->clear();
    const int device = selected;
    const auto pages = board->names();
    const auto qml = panels->names();
    auto add = [this, device](QString name, int index, bool isQml) {
        name.replace('&', "&&").replace('\t', ' ').replace('\n', ' ');
        auto item = hmiSwitcher->addAction(isQml ? name + "\tQML" : name);
        item->setCheckable(true);
        item->setChecked(isQml ? panels->current() == index : !panels->current() && board->current() == index);
        connect(item, &QAction::triggered, this, [this, device, isQml, index] {
            if (device != selected || page != 1 || board->editing())
                return;
            RuntimeLog::event(isQml ? "hmi.qml" : "hmi.components", selected, page);
            if (isQml) {
                if (index != panels->current() || !panels->loaded())
                    panels->select(index);
            } else {
                if (!board->select(index))
                    return;
                if (panels->current())
                    panels->enableWidgets();
            }
            refreshBoard();
        });
    };
    for (int i = 0; i < pages.size(); ++i)
        add(pages[i], i, false);
    if (!pages.isEmpty() && qml.size() > 1)
        hmiSwitcher->addSeparator();
    for (int i = 1; i < qml.size(); ++i)
        add(qml[i], i, true);
}

void Window::buildHmiMenu(QMenu *menu) {
    hmiSwitcher = menu->addMenu("切换界面");
    hmiSwitcher->setObjectName("hmiSwitcher");
    connect(hmiSwitcher, &QMenu::aboutToShow, this, &Window::populateHmiSwitcher);
    auto open = [this] {
        if (!panels->available() || panels->current() != 0)
            action("createBoard");
        else
            go(1);
    };
    auto command = [&](const QString &label, const QString &key, std::function<void()> execute) {
        auto item = menu->addAction(label, this, execute);
        item->setObjectName(key);
        return item;
    };
    menu->addSeparator();
    auto create = command("新建界面", "boardNew", [this, open] { open(); board->edit(true); });
    auto edit = command("编辑界面", "boardEdit", [this, open] { open(); board->edit(false); });
    auto add = command("添加小组件…", "boardAdd", [this, open] {
        open();
        emit hmiCommand("add");
    });
    add->setShortcut(QKeySequence("Ctrl+Shift+A"));
    auto importPage = command("导入 QML 界面…", "importQml", [this] { action("importQml"); });
    auto manage = menu->addMenu("管理界面");
    manage->addAction("导入组件界面 JSON…", this, [this, open] { open(); board->importLayout(); });
    auto save = manage->addAction("导出当前界面 JSON…", this, [this] { board->exportLayout(); });
    auto reload = manage->addAction("重新加载界面", this, [this] { projects->reloadPanel(); });
    manage->addSeparator();
    auto reset = manage->addAction("恢复默认组件…", this, [this] {
        if (QMessageBox::question(this, "恢复默认组件", "将当前界面恢复为默认组件？",
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes) {
            board->edit(false);
            board->reset();
        }
    });
    auto erase = manage->addAction("删除当前界面…", this, [this] {
        if (QMessageBox::question(this, "删除界面", "删除界面「" + board->title() + "」？",
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
            board->erase();
    });
    auto remove = manage->addAction("移除当前界面…", this, [this] { panels->remove(); });
    menu->addSeparator();
    auto folders = menu->addMenu("打开目录");
    auto hmiFolder = folders->addAction("工程 HMI", this, [this] {
        const auto folder = QFileInfo(projects->path()).dir().filePath("HMI");
        if (projects->path().isEmpty() || !QDir(folder).exists())
            return notify("请先保存工程以创建 HMI 目录");
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    });
    folders->addAction("小组件", this, [this] { board->widgets()->browse(); });
    folders->addAction("示例界面", this, [this] { panels->browse(); });
    menu->addSeparator();
    auto syncActions = [=, this] {
        const bool editing = board->editing();
        const bool qml = panels->current() > 0;
        hmiSwitcher->setEnabled(!editing);
        create->setEnabled(!editing);
        edit->setEnabled(!editing && !qml);
        add->setEnabled(!qml);
        manage->setEnabled(!editing);
        importPage->setEnabled(!editing);
    };
    connect(board, &Board::layoutChanged, menu, syncActions);
    connect(panels, &Panels::changed, menu, syncActions);
    syncActions();
    connect(menu, &QMenu::aboutToShow, this, [=, this] {
        if (!selected || page != 1)
            return;
        hmiFolder->setEnabled(!projects->path().isEmpty());
        const bool qml = panels->current() > 0;
        const bool manyPages = board->names().size() > 1;
        save->setVisible(!qml);
        reset->setVisible(!qml);
        erase->setVisible(!qml && manyPages);
        reload->setVisible(qml);
        remove->setVisible((qml || !manyPages) && (panels->external() || panels->names().size() == 3));
    });
}

void Window::exportProfiles() {
    auto path = QFileDialog::getSaveFileName(this, "导出设备配置", "ProbeStation.json", "JSON (*.json)");
    if (path.isEmpty())
        return;
    QJsonArray a;
    for (auto &d : devices)
        a << d.json();
    auto data = QJsonDocument(QJsonObject{{"format", "probestation-qt-1"}, {"devices", a}}).toJson();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        notify("配置导出失败", true);
    else
        notify("配置已保存");
}
void Window::projectSettings() {
    if (!selected || busy || closing)
        return;
    const auto device = devices.value(selected);
    const auto file = projects->path();
    QDialog dialog(this);
    dialog.setObjectName("projectSettings");
    dialog.setWindowTitle("工程设置");
    dialog.setMinimumWidth(540);
    auto grid = new QGridLayout(&dialog);
    grid->setContentsMargins(22, 20, 22, 18);
    grid->setSpacing(14);
    grid->setColumnStretch(1, 1);
    auto label = [&](const QString &text, int width) {
        auto value = new QLabel;
        value->setTextFormat(Qt::PlainText);
        value->setText(value->fontMetrics().elidedText(text, Qt::ElideMiddle, width));
        value->setToolTip(text);
        return value;
    };
    auto title = label(file.isEmpty() ? device.name : QFileInfo(file).completeBaseName(), 470);
    title->setStyleSheet("font-size:16px;font-weight:600;");
    grid->addWidget(title, 0, 0, 1, 3);
    auto entry = label(file.isEmpty() ? "本机工作副本" : QDir::toNativeSeparators(file), 470);
    entry->setTextInteractionFlags(Qt::TextSelectableByMouse);
    grid->addWidget(entry, 1, 0, 1, 3);
    auto rule = new QFrame;
    rule->setFixedHeight(1);
    rule->setStyleSheet("background:palette(midlight);");
    grid->addWidget(rule, 2, 0, 1, 3);
    enum Target { Communication = 2, Points, Dashboard, Create, Import };
    auto button = [&](const QString &text, Target target) {
        auto b = new QPushButton(text);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, &dialog, [&dialog, target] { dialog.done(target); });
        return b;
    };
    grid->addWidget(new QLabel("设备"), 3, 0);
    grid->addWidget(label(device.name + "  ·  " + device.endpoint(), 290), 3, 1);
    auto communication = button("通信设置…", Communication);
    communication->setEnabled(!device.archived);
    grid->addWidget(communication, 3, 2);
    int count = 0;
    for (const auto &group : device.groups)
        count += group.points.size();
    grid->addWidget(new QLabel("点位"), 4, 0);
    auto summary = new QLabel;
    grid->addWidget(summary, 4, 1);
    auto points = button("管理点位…", Points);
    grid->addWidget(points, 4, 2);
    auto sync = [this, points, summary, device, count] {
        points->setEnabled(!running() && !device.archived && !busy);
        auto text = QString("%1 个分组 · %2 个点位").arg(device.groups.size()).arg(count);
        if (running())
            text += "  ·  停止后可编辑";
        summary->setText(text);
    };
    connect(this, &Window::stateChanged, &dialog, sync);
    sync();
    grid->addWidget(new QLabel("HMI"), 5, 0);
    if (panels->available()) {
        grid->addWidget(
            label(panels->current() ? panels->names().value(panels->current()) : board->title(), 290), 5, 1);
        grid->addWidget(button("进入 HMI", Dashboard), 5, 2);
    } else {
        auto choices = new QHBoxLayout;
        choices->addWidget(button("创建组件式 HMI", Create));
        choices->addWidget(button("导入 QML 界面…", Import));
        choices->addStretch();
        grid->addLayout(choices, 5, 1, 1, 2);
    }
    auto close = new QDialogButtonBox(QDialogButtonBox::Close);
    close->button(QDialogButtonBox::Close)->setText("关闭");
    connect(close, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    grid->addWidget(close, 6, 0, 1, 3);
    connect(this, &Window::selectionChanged, &dialog, &QDialog::reject);
    const auto target = dialog.exec();
    if (selected != device.id || closing || busy)
        return;
    switch (target) {
    case Communication:
        communicationSettings();
        break;
    case Points:
        managePoints({});
        break;
    case Dashboard:
        go(1);
        break;
    case Create:
        action("createBoard");
        break;
    case Import:
        action("importQml");
        break;
    }
}

void Window::communicationSettings() {
    if (!selected || busy || closing || isArchived())
        return;
    const int id = selected;
    const bool active = running();
    QPointer<Channel> channel = connections.value(id);
    auto original = devices.value(id);
    auto next = original;
    if (!editDevice(this, next, active ? DeviceForm::RunningCommunication : DeviceForm::Communication) ||
        original.json() == next.json())
        return;
    if (closing || busy || id != selected || devices.value(id).json() != original.json() ||
        active != running() || channel != connections.value(id))
        return notify("当前工程或连接状态已变化，请重新打开通信设置。");
    auto renamed = original;
    renamed.name = next.name;
    const bool restart = active && renamed.json() != next.json();
    if (restart) {
        if (auto error = connectionConflict(next); !error.isEmpty())
            return notify(error, true);
        if (channel->hasPendingWrite())
            return notify("正在写入，请等待写入结束再调整通信设置。", true);
    }
    if (!finishDraft())
        return;
    // Keep the current channel intact until both the local and project copies are saved.
    QString error;
    if (!config.save(next, error))
        return notify(error, true);
    devices[id] = next;
    if (!projects->saveProfile(id)) {
        const auto reason = projects->error();
        devices[id] = original;
        if (!config.save(original, error))
            return notify(reason + "\n无法恢复本机配置 · " + error, true);
        return notify(reason + "\n本次通信修改已撤销，原连接保持不变。", true);
    }
    if (restart)
        setProjectRunning(id, false);
    if (original.sourceChanged(next)) {
        latest.remove(id);
        series.remove(id);
        states.remove(id);
        failed.remove(id);
        selectDevice(id);
    } else {
        liveData->updateCommunication(next);
        emit selectionChanged();
    }
    updateState();
    if (restart) {
        setProjectRunning(id, true);
        if (!running() || hasFailure())
            return notify("已保存通信设置 · " + stateText(), true);
    }
    notify(restart ? "已保存通信设置，已按新参数重新启动。" : "已保存通信设置。");
}

void Window::managePoints(const QString &pointKey) {
    if (!selected || busy || isArchived() || running()) {
        notify(running() ? "请先停止采集或监听，再管理点位。" : "当前工程暂时无法编辑。");
        return;
    }
    if (!finishDraft())
        return;
    auto d = devices.value(selected);
    const auto before = d.json();
    if (!editPoints(this, d, pointKey) || before == d.json())
        return;
    if (closing || busy || selected != d.id || before != devices.value(d.id).json() || running())
        return notify("当前工程或连接状态已变化，请重新打开点位管理。");
    QString error;
    if (!saveProfile(d, error))
        notify(error, true);
}
void Window::newProject() {
    Device d;
    d.name = "新工程";
    Group g;
    g.count = 10;
    for (int i = 0; i < g.count; ++i) {
        Point p;
        p.name = "寄存器 " + QString::number(i);
        p.address = i;
        g.points << p;
    }
    d.groups << g;
    projects->create(d, true);
}
bool Window::saveProfile(Device &d, QString &error) {
    if (!config.save(d, error))
        return false;
    devices[d.id] = d;
    latest.remove(d.id);
    series.remove(d.id);
    states.remove(d.id);
    failed.remove(d.id);
    if (selected && selected != d.id) {
        if (!order.contains(d.id))
            order << d.id;
        rebuildRows();
    } else {
        populate(d.id);
    }
    if (projects->saveProfile(d.id))
        return true;
    error = projects->error();
    return false;
}
void Window::archiveDevice() {
    if (!selected)
        return;
    auto d = devices.value(selected);
    if (connections.contains(selected)) {
        notify("请先停止该设备");
        return;
    }
    if (QMessageBox::question(this, d.archived ? "恢复设备" : "归档设备",
                              d.name + "  #" + QString::number(d.id) +
                                  (d.archived ? "\n恢复后保持停止，手动启动通信。"
                                              : "\n将停止使用此配置并保留历史和实验，可随时恢复。")) !=
        QMessageBox::Yes)
        return;
    QString error;
    d.archived = !d.archived;
    if (!saveProfile(d, error))
        notify(error, true);
}
void Window::addDemo() {
    auto d = Device::example();
    QString error;
    if (!config.save(d, error)) {
        notify(error, true);
        return;
    }
    devices[d.id] = d;
    populate(d.id);
    go(0);
    toggleDevice(d.id);
}
void Window::importProfiles() {
    auto path = QFileDialog::getOpenFileName(this, "导入配置", {}, "设备配置 (*.json)");
    if (path.isEmpty())
        return;
    QString error;
    QList<Device> profiles;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        notify(file.errorString(), true);
        return;
    }
    auto doc = QJsonDocument::fromJson(file.readAll()).object();
    if (doc["format"] == "probestation-qt-1")
        for (auto v : doc["devices"].toArray())
            profiles << Device::parse(v.toObject());
    if (profiles.isEmpty()) {
        notify("没有识别到有效的 ProbeStation 设备配置", true);
        return;
    }
    int count = 0;
    for (auto &d : profiles)
        for (auto &g : d.groups)
            count += g.points.size();
    if (QMessageBox::question(this, "导入配置",
                              QString("追加 %1 台设备、%2 个点位？\n同名设备将分开保存，导入后不会自动连接。")
                                  .arg(profiles.size())
                                  .arg(count)) != QMessageBox::Yes)
        return;
    if (!config.importDevices(profiles, error)) {
        notify(error, true);
        return;
    }
    for (auto &d : profiles)
        devices[d.id] = d;
    populate(profiles.first().id);
    notify("配置已导入");
}
void Window::populate(int id, int target) {
    const auto stored = QSettings(root + "/layout.ini", QSettings::IniFormat).value("order").toStringList();
    order.clear();
    for (const auto &text : stored)
        if (auto key = text.toInt(); devices.contains(key) && !order.contains(key))
            order << key;
    for (int key : devices.keys())
        if (!order.contains(key))
            order << key;
    rebuildRows();
    selectDevice(id, target);
}
QVariantMap Window::projectState(int id) const {
    const auto *c = connections.value(id);
    const auto *health = c && !c->masterStatus().link.isEmpty() ? &c->masterStatus() : nullptr;
    const auto status = devices.value(id).archived ? QStringLiteral("已归档") : states.value(id, "未启动");
    QString headline = storageErrors.contains(id) ? QStringLiteral("采集已停止") : status.section(" · ", 0, 0);
    QString tone = failed.contains(id) ? "bad" : c ? "good" : "idle";
    if (health) {
        headline = health->headline;
        tone = health->linkError ? "bad"
               : health->partialFailure() || health->awaiting ? "warn"
               : health->failed ? "bad" : "good";
    }
    return {{"running", c != nullptr},
            {"canToggle", canToggle(id)},
            {"failed", failed.contains(id)},
            {"waiting", health && health->awaiting},
            {"summary", headline},
            {"tone", tone},
            {"alarms", c ? c->alarmCount() : 0},
            {"hint", status}};
}

void Window::refreshProjectState(int id) {
    const auto key = QString::number(id);
    const auto state = projectState(id);
    if (rowStates.value(key) != state) {
        rowStates.insert(key, state);
        emit projectStatesChanged();
    }
}

void Window::rebuildRows() {
    // ListView recreates all delegates when its QVariantList changes. Keep volatile
    // channel state separate so polling cannot reset scroll, focus or open menus.
    QVariantList rows;
    QVariantMap nextStates;
    for (int key : std::as_const(order)) {
        const auto &d = devices[key];
        const auto entry = projects->fileFor(key);
        rows << QVariantMap{{"id", key},
                            {"name", entry.isEmpty() ? d.name : QFileInfo(entry).completeBaseName()},
                            {"deviceName", d.name},
                            {"endpoint", d.endpoint()},
                            {"archived", d.archived},
                            {"hasBoard", panels && panels->availableFor(key)}};
        nextStates.insert(QString::number(key), projectState(key));
    }
    if (nextStates != rowStates) {
        rowStates = std::move(nextStates);
        emit projectStatesChanged();
    }
    if (rows != deviceRows) {
        deviceRows = std::move(rows);
        emit devicesChanged();
    }
}
void Window::reorder(int from, int to) {
    if (from < 0 || to < 0 || from >= order.size() || to >= order.size() || from == to)
        return;
    order.move(from, to);
    QStringList ids;
    for (int key : std::as_const(order))
        ids << QString::number(key);
    QSettings(root + "/layout.ini", QSettings::IniFormat).setValue("order", ids);
    rebuildRows();
}
void Window::setSidebar(bool value) {
    if (rail != value) {
        rail = value;
        emit sidebarChanged();
        scheduleWorkspace();
    }
}
void Window::setSideWidth(int value) {
    value = qBound(175, value, 430);
    if (railWidth != value) {
        railWidth = value;
        if (railDock && !railDock->isHidden())
            resizeDocks({railDock}, {railWidth}, Qt::Horizontal);
        emit widthChanged();
        scheduleWorkspace();
    }
}
void Window::openProjectFolder(int id) {
    const auto entry = projects->fileFor(id);
    if (entry.isEmpty())
        return;
    const auto dir = QFileInfo(entry).absolutePath();
    if (!QDir(dir).exists() || !QDesktopServices::openUrl(QUrl::fromLocalFile(dir)))
        notify("无法打开工程文件夹 · " + QDir::toNativeSeparators(dir));
}
void Window::deviceMenu(int id) {
    // Selecting another project can prompt for a draft and rebuild the QML delegate.
    // Return to Qt before doing either and never run a nested menu event loop.
    QTimer::singleShot(0, this, [this, id, pos = QCursor::pos()] {
        if (closing || QApplication::activePopupWidget() || !choose(id))
            return;
        RuntimeLog::event("project.menu", id, page);
        auto menu = new QMenu(this);
        menu->setObjectName("projectContextMenu");
        connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
        connect(this, &Window::selectionChanged, menu, &QMenu::close);
        menu->addAction("工程设置…", this, &Window::projectSettings);
        auto link = menu->addAction("通信设置…", this, &Window::communicationSettings);
        auto folder = menu->addAction("打开所在目录", this, [this, id] { openProjectFolder(id); });
        folder->setEnabled(!projects->fileFor(id).isEmpty());
        menu->addSeparator();
        menu->addAction("复制设备配置", this, [this, id] {
            if (selected != id || !finishDraft())
                return;
            auto d = devices.value(id);
            d.id = 0;
            d.name += " · 副本";
            d.archived = false;
            QString error;
            if (!config.save(d, error))
                return notify(error, true);
            devices[d.id] = d;
            populate(d.id);
        });
        auto archiveAction =
            menu->addAction(isArchived() ? "恢复设备" : "归档设备", this, [this] { action("archive"); });
        auto sync = [this, archiveAction, link] {
            link->setEnabled(!isArchived() && !busy);
            archiveAction->setEnabled(!running() && !busy);
        };
        sync();
        connect(this, &Window::stateChanged, menu, sync);
        menu->popup(pos);
    });
}
bool Window::finishDraft() {
    if (!board || !board->editing() || board->save(board->title()))
        return true;
    notify("HMI 保存失败 · " + board->error());
    return false;
}
bool Window::choose(int id) {
    if (!devices.contains(id))
        return false;
    if (selected != id) {
        if (!finishDraft())
            return false;
        selectDevice(id);
    }
    return true;
}
bool Window::navigate(int id, int index) {
    if (!devices.contains(id) || index < 0 || index >= pageTitles().size() || (index == 1 && !panels->availableFor(id)))
        return false;
    if (id != selected) {
        if (!finishDraft())
            return false;
        selectDevice(id, index);
    } else
        go(index);
    return true;
}
void Window::selectDevice(int id, int target) {
    const bool switching = selected != id;
    if (workspaceTimer.isActive())
        saveWorkspace();
    QScopedValueRollback<bool> guard(restoringWorkspace, true);
    if (switching) {
        RuntimeLog::event("project.select", id);
        projects->check();
        // Release the previous QML host before binding another device.
        go(0);
        if (target < 0)
            target = projects->pageFor(id);
    }
    selected = id;
    diagnostics->setPlainText(logs.value(id).join('\n'));
    liveData->selectDevice();
    archive->resetDevice();
    board->widgets()->setProject(projects->fileFor(id));
    board->setDevice(devices.value(id));
    panels->setDevice(devices.value(id));
    if (selected && page == 1)
        refreshBoard();
    emit selectionChanged();
    if (switching && target > 0)
        go(target);
    if (switching && surface && id)
        restoreWorkspace();
    updateState();
}
void Window::refreshBoard() {
    if (!selected || !board)
        return;
    auto channel = connections.value(selected);
    QSet<int> paused;
    const auto &device = devices[selected];
    if (channel)
        for (int i = 0; i < device.groups.size(); ++i)
            if (channel->paused(i))
                paused.insert(i);
    bool online = channel && !hasFailure();
    if (panels->current() == 0)
        board->refresh(latest[selected], online, paused);
    else
        panels->refresh(latest[selected], channel, online, paused, dark);
}
void Window::go(int index) {
    if (!selected || index < 0 || index >= pageTitles().size() || index == page ||
        (index == 1 && !panels->available() && !importingPanel))
        return;
    if (isFullScreen())
        toggleFullScreen();
    page = index;
    RuntimeLog::event("page.select", selected, page);
    if (page == 1)
        refreshBoard();
    emit pageChanged();
}
void Window::toggleFullScreen() {
    if (workspaceTimer.isActive())
        saveWorkspace();
    QScopedValueRollback<bool> guard(restoringWorkspace, true);
    if (!selected || (!isFullScreen() && (!panels->available() || board->editing())))
        return;
    if (isFullScreen()) {
        if (previousMaximized)
            showMaximized();
        else
            showNormal();
        menuWidget()->show();
        statusBar()->show();
        restoreState(normalDocks);
    } else {
        go(1);
        previousMaximized = isMaximized();
        normalDocks = saveState();
        logDock->hide();
        aiDock->hide();
        statusBar()->hide();
        menuWidget()->hide();
        showFullScreen();
    }
    emit presentationChanged();
}
void Window::writePoint(const QString &key) {
    if (liveData && !busy && !closing && !QApplication::activeModalWidget())
        liveData->writePoint(key);
}
void Window::action(const QString &name) {
    if ((name == "demo" || name == "add" || name == "import" || name == "archive") &&
        !finishDraft())
        return;
    if (name == "demo")
        addDemo();
    else if (name == "add")
        newProject();
    else if (name == "communication")
        communicationSettings();
    else if (name == "archive")
        archiveDevice();
    else if (name == "toggle")
        toggleDevice(selected);
    else if (name == "import")
        importProfiles();
    else if (name == "export")
        exportProfiles();
    else if (name == "backup")
        backupProject();
    else if (name == "restore")
        restoreBackup();
    else if (name == "maintenance")
        maintenanceSettings();
    else if (name == "folder")
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(history.pathFor(selected)).absolutePath()));
    else if (name == "batchExport")
        batchExport();
    else if (name == "theme")
        theme(!dark);
    else if (name == "settings") {
        if (!isVisible() || isFullScreen())
            return;
        // The shortcut still works with the rail collapsed. Anchor to the workspace in that case.
        auto host = railDock->isVisible() ? qobject_cast<QQuickWidget *>(railDock->widget()) : surface;
        QPoint anchor(6, statusBar()->y());
        if (host && host->rootObject()) {
            auto entry = host->rootObject()->findChild<QQuickItem *>("softwareSettings");
            if (entry && entry->isVisible())
                anchor = host->mapTo(this, entry->mapToScene(QPointF()).toPoint());
        }
        settingsMenu->popup(mapToGlobal(anchor - QPoint(0, settingsMenu->sizeHint().height() + 4)));
    } else if (name == "diagnostics")
        logDock->setVisible(!logDock->isVisible());
    else if (name == "createBoard") {
        if (selected) {
            panels->enableWidgets();
            go(1);
            refreshBoard();
        }
    } else if (name == "importQml") {
        if (!selected)
            return notify("请先添加设备或体验模拟采集");
        if (!finishDraft())
            return;
        const QString path = QFileDialog::getOpenFileName(
            this, "导入 QML 界面", QCoreApplication::applicationDirPath() + "/examples", "QML 界面 (*.qml)");
        if (path.isEmpty())
            return;
        const int previous = page;
        QScopedValueRollback<bool> guard(importingPanel, true);
        go(1);
        if (!panels->importFromFile(path)) {
            go(previous);
            notify(panels->error());
        } else {
            refreshBoard();
            notify(projects->path().isEmpty() ? "已导入 QML 界面 · 按 Ctrl+S 保存到工程" : "已导入 QML 界面");
        }
    }
}
Range Window::range() const {
    return archive->range();
}
void Window::loadExperiments() {
    archive->loadExperiments();
}
bool Window::canToggle(int id) const {
    auto device = devices.constFind(id);
    return device != devices.cend() && !device->archived && !storageErrors.contains(id) && !busy;
}
void Window::setProjectRunning(int id, bool run) {
    if (connections.contains(id) != run)
        toggleDevice(id);
}
QString Window::connectionConflict(const Device &d) const {
    for (auto id : connections.keys()) {
        if (id == d.id)
            continue;
        const auto other = devices.value(id);
        if (d.transport == "rtu" && other.transport == "rtu" &&
            other.path.compare(d.path, Qt::CaseInsensitive) == 0 && !Channel::canShare(d, other))
            return "共享串口需要两台设备均为主站，且波特率、校验位、数据位和停止位一致";
        if (d.transport == "tcp" && other.transport == "tcp" && d.slave && other.slave &&
            d.port == other.port && d.host == other.host)
            return "监听地址和端口正在被工程「" + other.name + "」使用。";
    }
    return {};
}
void Window::toggleDevice(int id) {
    if (!canToggle(id))
        return;
    if (auto c = connections.take(id)) {
        RuntimeLog::event("device.stop", id);
        hmi->cancel(id, true);
        c->stop();
        c->deleteLater();
        states[id] = "已停止";
        failed.remove(id);
        updateState();
        flush();
        return;
    }
    auto &d = devices[id];
    if (auto error = connectionConflict(d); !error.isEmpty())
        return notify(error, true);
    RuntimeLog::event("device.start", id);
    auto *c = new Channel(d, this);
    connections[id] = c;
    connect(c, &Channel::alarmCountChanged, this, [this, id, c] {
        if (connections.value(id) == c)
            refreshProjectState(id);
    });
    connect(c, &Channel::status, this, [this, id, c](QString text, bool bad) {
        if (connections.value(id) != c)
            return;
        if (bad || !c->running())
            hmi->cancel(id, true);
        const bool failureChanged = bad != failed.contains(id);
        if (failureChanged)
            RuntimeLog::event(bad ? "device.error" : "device.recovered", id);
        states[id] = text;
        if (bad)
            failed.insert(id);
        else
            failed.remove(id);
        if (!c->running()) {
            connections.remove(id);
            c->deleteLater();
        }
        refreshProjectState(id);
        if (selected == id) {
            // Switch the freshness of the readings in the same frame as the
            // error indicator. Ordinary samples still use the 100 ms timer.
            if (failureChanged && liveData && (!tray || !tray->inBackground())) {
                dirty = false;
                liveData->refresh();
            } else {
                dirty = true;
            }
            refreshFooter();
            emit stateChanged();
        }
    });
    connect(c, &Channel::samples, this, &Window::onSamples);
    connect(c, &Channel::diagnostic, this, [this, id](const QString &s) { log(id, s); });
    connect(c, &Channel::written, this, [this, c, id, name = d.name](QString msg, bool ok) {
        // Route the reply before another client can start a write on this channel.
        const bool shown = liveData->deliverWriteResult(c, msg, ok);
        post([this, id, name, msg, ok, shown] {
            if (devices.contains(id))
                log(id, msg);
            if (ok || !shown)
                notify(name + " · " + msg, !ok);
        });
    });
    c->start();
    updateState();
}
void Window::refreshFooter() {
    if (!selected || !devices.contains(selected)) {
        contextStatus->hide();
        linkStatus->setStyleSheet({});
        linkStatus->setToolTip("通信诊断");
        linkStatus->setText("●  未选择设备");
        warningStatus->setText("告警  0");
        if (!warningStatus->styleSheet().isEmpty())
            warningStatus->setStyleSheet({});
        return;
    }
    const auto &d = devices[selected];
    const auto route = "   /   " + pageTitles().value(page) + (d.slave ? "    从站" : "    主站");
    const auto entry = projects->path();
    static_cast<ContextButton *>(contextStatus)
        ->describe(d.name + (projects->modified() ? " •" : ""), route, " · " + d.endpoint());
    const auto hint =
        contextStatus->text() + "\n" +
        (entry.isEmpty() ? "本机工作副本 · Ctrl+S 保存为工程" : QDir::toNativeSeparators(entry)) +
        "\n点击切换工程栏 · Ctrl+B\n右键打开历史数据或数据管理";
    if (contextStatus->toolTip() != hint)
        contextStatus->setToolTip(hint);
    contextStatus->setVisible(statusBar()->currentMessage().isEmpty());
    const auto status = stateText();
    const auto *c = connections.value(selected);
    const auto state = rowStates.value(QString::number(selected)).toMap();
    QString linkHint = d.name + " · " + d.endpoint() + "\n" + status;
    auto tint = [](QToolButton *b, QString color) {
        auto s = color.isEmpty() ? QString() : "QToolButton#footerItem {color:" + color + ";}";
        if (b->styleSheet() != s)
            b->setStyleSheet(s);
    };
    const auto summary = "●  " + state.value("summary").toString() + "  ▲";
    if (linkStatus->text() != summary)
        linkStatus->setText(summary);
    tint(linkStatus, statusColor(state.value("tone").toString(), dark));
    const int alarms = liveData ? liveData->alarmCount() : 0;
    if (c && d.slave)
        linkHint = QString("%1 · 请求 %2 · TCP 连接 %3").arg(d.name).arg(c->requestCount()).arg(c->clientCount());
    linkHint += isArchived() ? "\n点击恢复工程或查看通信诊断" : "\n点击打开通信设置或通信诊断";
    if (linkStatus->toolTip() != linkHint)
        linkStatus->setToolTip(linkHint);
    warningStatus->setText("告警  " + QString::number(alarms));
    tint(warningStatus, alarms ? "#ed625c" : "");
}
QString Window::stateText() const {
    if (isArchived())
        return "已归档";
    return states.value(selected, "未启动");
}
void Window::updateState() {
    dirty = true;
    rebuildRows();
    refreshFooter();
    emit stateChanged();
}
void Window::log(int id, const QString &line) {
    if (pause->isChecked())
        return;
    auto &cache = logs[id];
    cache << line;
    if (cache.size() > 500)
        cache.removeFirst();
    if (selected == id)
        diagnostics->appendPlainText(line);
}
void Window::onSamples(Batch batch) {
    if (batch.isEmpty())
        return;
    ops->publish(batch);
    auto id = batch.first().device;
    auto &streams = series[id];
    for (const auto &r : batch) {
        latest[id][r.key] = r;
        streams[r.key].append(r);
    }
    pending.append(std::move(batch));
    if (id == selected)
        dirty = true;
    if (pending.size() >= 500 && !saving)
        flush();
    if (inFlight + pending.size() > 250000) {
        for (int device : connections.keys()) {
            auto c = connections.take(device);
            c->stop();
            c->deleteLater();
            states[device] = "缓存积压，采集已停止";
            failed.insert(device);
        }
        updateState();
        notify("历史写入积压，设备已停止，请检查磁盘。", true);
    }
}
void Window::notify(const QString &text, bool error) {
    if (tray && tray->inBackground()) {
        if (error)
            tray->alert(text, true);
        statusBar()->showMessage(text, 6500);
    } else if (error)
        QMessageBox::warning(this, "ProbeStation", text);
    else
        statusBar()->showMessage(text, 6500);
}
void Window::post(std::function<void()> cb) {
    QMetaObject::invokeMethod(
        this,
        [this, cb = std::move(cb)] {
            if (!closing)
                cb();
        },
        Qt::QueuedConnection);
}
void Window::work(std::function<void()> job) {
    // Wait only for batches submitted before this job. New samples may commit during a long export.
    pool.start([this, job = std::move(job), barrier = lastSave] {
        try {
            if (barrier.valid())
                barrier.wait();
            job();
        } catch (const std::exception &e) {
            auto text = QString::fromUtf8(e.what());
            post([this, text] { notify(text, true); });
        }
    });
}
void Window::drainStorage() {
    // Bindings must not change while a queued query, backup or batch still uses the old file.
    flush();
    writerPool.waitForDone();
    pool.waitForDone();
}
void Window::flush() {
    if (pending.isEmpty())
        return;
    Batch data;
    data.swap(pending);
    inFlight += data.size();
    // Fast commits stay silent. Show a pending write only if the queue remains busy.
    if (!saving && failedBatches.isEmpty())
        saveNotice.start(1500);
    saving = true;
    std::promise<void> committed;
    lastSave = committed.get_future().share();
    writerPool.start([this, data = std::move(data), committed = std::move(committed)]() mutable {
        const auto count = data.size();
        const auto time = data.last().time;
        QMap<int, Batch> batches;
        for (auto &sample : data)
            batches[sample.device].append(std::move(sample));
        data.clear();
        Batch unsaved;
        QStringList errors;
        for (auto it = batches.cbegin(); it != batches.cend(); ++it) {
            try {
                history.append(it.value());
            } catch (const std::exception &e) {
                unsaved.append(it.value());
                errors << history.pathFor(it.key()) + " · " + QString::fromUtf8(e.what());
            }
        }
        committed.set_value();
        QMetaObject::invokeMethod(
            this,
            [this, error = errors.join('\n'), count, time, data = std::move(unsaved)] {
                inFlight -= count;
                saving = inFlight > 0;
                if (!saving || !error.isEmpty())
                    saveNotice.stop();
                if (!error.isEmpty()) {
                    RuntimeLog::event("history.error");
                    failedBatches.append(data);
                    persistence->setText("历史写入失败 · " + num(failedBatches.size()) + " 条待核对");
                    persistence->setToolTip(error + "\n点击打开数据管理");
                    persistence->setStyleSheet(QString("QToolButton#footerItem {color:%1;}")
                                                   .arg(dark ? "#ef6561" : "#b42318"));
                    persistence->show();
                    for (const auto &reading : data) {
                        const auto device = reading.device;
                        if (storageErrors.contains(device))
                            continue;
                        storageErrors.insert(device);
                        if (auto c = connections.take(device)) {
                            c->stop();
                            c->deleteLater();
                        }
                        states[device] = "历史写入失败 · 采集已停止";
                        failed.insert(device);
                    }
                    updateState();
                    if (!closing)
                        notify(error + "\n相关设备已停止采集。退出时可保存这些采样的应急副本。", true);
                } else if (failedBatches.isEmpty()) {
                    lastSavedSample = time;
                    if (!saving && !persistence->isHidden()) {
                        persistence->hide();
                        persistence->setText({});
                    }
                }
            },
            Qt::QueuedConnection);
    });
}
void Window::enableTray() {
    if (tray)
        return;
    tray = new SystemTray(this, root, settingsMenu);
    connect(hmi, &Hmi::notice, tray, [this](const QString &message) {
        if (tray->inBackground())
            tray->alert(message, false);
    });
}

void Window::closeEvent(QCloseEvent *event) {
    if (tray && !tray->shouldExit()) {
        event->ignore();
        return;
    }
    if (busy || !projects->prepareExit()) {
        event->ignore();
        return;
    }
    if (isFullScreen())
        toggleFullScreen();
    closing = true;
    flushTimer.stop();
    for (auto c : connections)
        c->stop();
    flush();
    writerPool.waitForDone();
    pool.waitForDone();
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
    if (!failedBatches.isEmpty()) {
        auto path = QFileDialog::getSaveFileName(this, "保存未确认写入的采样", root + "/unsaved.json",
                                                 "JSON (*.json)");
        QJsonArray data;
        for (auto &s : failedBatches)
            data.append(QJsonObject{{"device", s.device},
                                    {"ms", s.time},
                                    {"point", s.key},
                                    {"label", s.name},
                                    {"address", s.address},
                                    {"fc", s.fc},
                                    {"slave", s.unit},
                                    {"raw", s.raw},
                                    {"words", s.words},
                                    {"display", s.display}});
        QSaveFile f(path);
        auto bytes = QJsonDocument(data).toJson();
        if (path.isEmpty() || !f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() ||
            !f.commit()) {
            if (QMessageBox::question(this, "存在未保存采样", "未保存副本，仍要退出吗？",
                                      QMessageBox::Yes | QMessageBox::No,
                                      QMessageBox::No) != QMessageBox::Yes) {
                closing = false;
                event->ignore();
                return;
            }
        }
    }
    QSettings settings(root + "/layout.ini", QSettings::IniFormat);
    settings.setValue("geometry", saveGeometry());
    if (enlargeCurve)
        enlargeCurve->setChecked(false);
    settings.setValue("ui/sidebarWidth", railWidth);
    settings.setValue("ui/sidebar", rail);
    if (!devices.isEmpty()) {
        settings.setValue("docks", saveState());
        settings.setValue("historyDockSized", historyDockSized);
        settings.setValue("experimentDockSized", experimentDockSized);
    }
    settings.setValue("dark", dark);
    event->accept();
}
} // namespace ps
