#include "systemtray.h"
#include <QtWidgets>

namespace ps {
namespace {
const QString closeModeKey = QStringLiteral("ui/closeBehavior");
}

SystemTray::SystemTray(QMainWindow *owner, const QString &root, QMenu *settings)
    : QObject(owner), window(owner), preferences(root + "/layout.ini", QSettings::IniFormat),
      icon(new QSystemTrayIcon(owner->windowIcon(), this)), choices(new QActionGroup(this)) {
    auto menu = new QMenu(owner);
    menu->setObjectName("trayMenu");
    auto show = menu->addAction("显示主窗口", this, &SystemTray::restore);
    menu->setDefaultAction(show);
    menu->addSeparator();
    menu->addAction("退出程序", this, &SystemTray::quit);
    icon->setToolTip("ProbeStation · 后台运行");
    icon->setContextMenu(menu);
    connect(icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            restore();
    });
    connect(icon, &QSystemTrayIcon::messageClicked, this, &SystemTray::restore);

    auto behavior = settings->addMenu("关闭窗口时");
    behavior->setObjectName("closeBehavior");
    auto option = [&](const QString &title, const QString &mode) {
        auto action = behavior->addAction(title, this, [this, mode] { select(mode); });
        action->setData(mode);
        action->setCheckable(true);
        choices->addAction(action);
        return action;
    };
    auto ask = option("每次询问", "ask");
    auto background = option("最小化到系统托盘", "tray");
    option("退出程序", "exit");
    const auto saved = preferences.value(closeModeKey).toString();
    ask->setChecked(true);
    for (auto choice : choices->actions())
        if (choice->data().toString() == saved)
            choice->setChecked(true);
    connect(behavior, &QMenu::aboutToShow, this,
            [background] { background->setEnabled(QSystemTrayIcon::isSystemTrayAvailable()); });
}

void SystemTray::select(const QString &mode) {
    for (auto action : choices->actions())
        if (action->data().toString() == mode)
            action->setChecked(true);
    preferences.setValue(closeModeKey, mode);
    preferences.sync();
}

QString SystemTray::ask(bool available) {
    QDialog dialog(window);
    dialog.setObjectName("closeChoice");
    dialog.setAttribute(Qt::WA_DontShowOnScreen, window->testAttribute(Qt::WA_DontShowOnScreen));
    dialog.setWindowTitle("关闭 ProbeStation");
    auto layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(14);
    auto title = new QLabel(available ? "关闭窗口后继续运行？" : "系统托盘不可用");
    title->setStyleSheet("font-size:16px;font-weight:600;");
    layout->addWidget(title);
    auto detail = new QLabel(
        available
            ? "后台运行时，采集、监听和定时写入会继续执行。\n单击系统托盘中的 ProbeStation 图标即可恢复窗口。"
            : "当前无法转到后台。退出会停止所有工程的采集和监听。");
    layout->addWidget(detail);
    auto remember = new QCheckBox("记住我的选择", &dialog);
    remember->setVisible(available);
    auto row = new QHBoxLayout;
    row->addWidget(remember);
    auto hint = new QLabel("可在左下角「设置」中更改", &dialog);
    hint->setVisible(available);
    row->addWidget(hint);
    row->addStretch();
    layout->addLayout(row);
    auto actions = new QHBoxLayout;
    actions->addStretch();
    auto button = [&](const QString &text, const QString &name, int result) {
        auto b = new QPushButton(text);
        b->setObjectName(name);
        actions->addWidget(b);
        connect(b, &QPushButton::clicked, &dialog, [&dialog, result] { dialog.done(result); });
        return b;
    };
    auto cancel = button("取消", "cancelClose", QDialog::Rejected);
    button("退出程序", "quitProgram", QDialog::Accepted);
    constexpr int minimizeToTray = 2;
    if (available)
        button("最小化到系统托盘", "primary", minimizeToTray)->setDefault(true);
    else
        cancel->setDefault(true);
    layout->addLayout(actions);
    const int result = dialog.exec();
    if (result == QDialog::Rejected)
        return {};
    const QString mode = result == QDialog::Accepted ? "exit" : "tray";
    if (remember->isChecked())
        select(mode);
    return mode;
}

bool SystemTray::shouldExit() {
    if (exiting || qApp->isSavingSession())
        return true;
    if (inBackground() || QApplication::activeModalWidget())
        return false;
    auto mode = choices->checkedAction()->data().toString();
    if (mode == "exit")
        return true;
    const bool available = QSystemTrayIcon::isSystemTrayAvailable();
    if (mode == "ask" || !available)
        mode = ask(available);
    if (mode != "tray")
        return mode == "exit";

    // This path must not close projects, stop channels or enter the normal shutdown sequence.
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return false;
    icon->show();
    if (!icon->isVisible())
        return false;
    quitOnLastWindow = QApplication::quitOnLastWindowClosed();
    QApplication::setQuitOnLastWindowClosed(false);
    for (auto dock : window->findChildren<QDockWidget *>())
        if (dock->isFloating() && dock->isVisible()) {
            floating << dock;
            dock->hide();
        }
    window->hide();
    return false;
}

bool SystemTray::inBackground() const {
    return icon->isVisible();
}

void SystemTray::alert(const QString &message, bool warning) {
    icon->showMessage("ProbeStation", message,
                      warning ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information);
}

void SystemTray::restore() {
    if (!inBackground())
        return;
    QApplication::setQuitOnLastWindowClosed(quitOnLastWindow);
    window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
    window->show();
    for (auto dock : std::as_const(floating))
        if (dock)
            dock->show();
    floating.clear();
    icon->hide();
    window->raise();
    window->activateWindow();
}

void SystemTray::quit() {
    // A rejected exit (e.g. failed project save) must leave a visible, usable window.
    restore();
    if (auto modal = QApplication::activeModalWidget()) {
        modal->raise();
        modal->activateWindow();
        return;
    }
    QScopedValueRollback guard(exiting, true);
    window->close();
}
} // namespace ps
