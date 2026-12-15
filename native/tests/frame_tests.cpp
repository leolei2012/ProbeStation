#include "window.h"
#include <QtTest>
#include <QtWidgets>
#include <qt_windows.h>
#include <dwmapi.h>

class FrameTests : public QObject {
    Q_OBJECT
  private slots:
    void trayLifecycle() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QString error;
        const bool originalQuit = QApplication::quitOnLastWindowClosed();
        ps::Range hidden;
        {
            ps::Window w(dir.path());
            w.setAttribute(Qt::WA_DontShowOnScreen);
            QVERIFY2(w.initialize(error), qPrintable(error));
            w.enableTray();
            w.show();
            w.action("demo");
            QPointer<ps::Channel> channel = w.findChild<ps::Channel *>();
            auto icon = w.findChild<QSystemTrayIcon *>();
            auto menu = w.findChild<QMenu *>("closeBehavior");
            auto close = w.findChild<QAbstractButton *>("closeWindow");
            auto floating = w.findChild<QDockWidget *>("diagnostics");
            QVERIFY(channel && channel->running() && icon && menu && close && floating);
            QVERIFY(!icon->isVisible() && !icon->icon().isNull());
            QVERIFY(menu->actions().first()->isChecked());
            auto choose = [&](const QString &key, bool remember) {
                bool seen = false;
                QTimer click;
                click.setSingleShot(true);
                connect(&click, &QTimer::timeout, &w, [&] {
                    auto dialog = w.findChild<QDialog *>("closeChoice");
                    QVERIFY(dialog);
                    auto guard = qScopeGuard([&] {
                        if (dialog->isVisible())
                            dialog->reject();
                    });
                    auto check = dialog->findChild<QCheckBox *>();
                    auto select = dialog->findChild<QPushButton *>(key);
                    QVERIFY(check && select && select->isVisible());
                    check->setChecked(remember);
                    if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                        QVERIFY(dialog->grab().save("tray-choice.png"));
                    seen = true;
                    select->click();
                });
                click.start(50);
                close->click();
                QVERIFY(seen);
            };
            choose("cancelClose", false);
            QVERIFY(w.isVisible() && channel->running() && !icon->isVisible());
            if (!QSystemTrayIcon::isSystemTrayAvailable()) {
                choose("quitProgram", false);
                QVERIFY(!w.isVisible() && !icon->isVisible());
                return;
            }
            floating->setAttribute(Qt::WA_DontShowOnScreen);
            floating->setFloating(true);
            floating->show();
            QVERIFY(floating->isFloating() && floating->isVisible());
            w.showMaximized();
            choose("primary", true);
            QVERIFY(!w.isVisible() && icon->isVisible() && !floating->isVisible());
            QVERIFY(menu->actions().at(1)->isChecked());
            QVERIFY(!QApplication::quitOnLastWindowClosed());
            hidden = {w.deviceId(), QDateTime::currentMSecsSinceEpoch() + 1, 0};
            QSignalSpy samples(channel, &ps::Channel::samples);
            QTRY_VERIFY_WITH_TIMEOUT(samples.count() >= 3, 5000);
            hidden.to = QDateTime::currentMSecsSinceEpoch() + 1;
            QVERIFY(channel->running() && icon->isVisible());
            icon->activated(QSystemTrayIcon::Trigger);
            QVERIFY(w.isVisible() && w.isMaximized() && !icon->isVisible());
            QVERIFY(floating->isFloating() && floating->isVisible());
            QCOMPARE(QApplication::quitOnLastWindowClosed(), originalQuit);
            // A system close request must follow the same preference as the custom title button.
            SendMessageW(reinterpret_cast<HWND>(w.winId()), WM_CLOSE, 0, 0);
            QTRY_VERIFY(!w.isVisible() && icon->isVisible());
            icon->contextMenu()->actions().first()->trigger();
            QVERIFY(w.isVisible() && !icon->isVisible());
            QVERIFY(!w.close());
            icon->contextMenu()->actions().last()->trigger();
            QVERIFY(!icon->isVisible() && !w.isVisible());
            QVERIFY(!channel || !channel->running());
            QCOMPARE(QApplication::quitOnLastWindowClosed(), originalQuit);
        }
        {
            ps::History db;
            db.open(dir.filePath("history.duckdb"));
            QVERIFY(db.stats(hidden).count >= 8);
        }
        ps::Window reopened(dir.path());
        reopened.setAttribute(Qt::WA_DontShowOnScreen);
        QVERIFY2(reopened.initialize(error), qPrintable(error));
        reopened.enableTray();
        reopened.findChild<QDockWidget *>("diagnostics")->setAttribute(Qt::WA_DontShowOnScreen);
        reopened.show();
        auto menu = reopened.findChild<QMenu *>("closeBehavior");
        QVERIFY(menu && menu->actions().at(1)->isChecked());
        menu->actions().first()->trigger();
        QVERIFY(menu->actions().first()->isChecked());
        menu->actions().at(1)->trigger();
        auto quit = reopened.findChild<QAction *>("exitApplication");
        QVERIFY(quit);
        quit->trigger();
        QVERIFY(!reopened.isVisible() && !reopened.findChild<QSystemTrayIcon *>()->isVisible());
    }
    void nativeFrame() {
        QTemporaryDir temp;
        ps::Window w(temp.path());
        w.setAttribute(Qt::WA_DontShowOnScreen);
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        auto hwnd = reinterpret_cast<HWND>(w.winId());
        QVERIFY(IsWindow(hwnd));
        QVERIFY(!IsWindowVisible(hwnd));
        auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        QVERIFY((style & WS_CAPTION) != WS_CAPTION);
        QVERIFY(style & WS_THICKFRAME);
        QVERIFY(style & WS_MAXIMIZEBOX);
        auto checkCorners = [&w] {
            QVERIFY(w.mask().isEmpty());
            QVERIFY(!w.testAttribute(Qt::WA_TranslucentBackground));
            if (QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows11) {
                constexpr DWORD cornerPreference = 33;
                DWORD preference = 0;
                auto handle = reinterpret_cast<HWND>(w.winId());
                auto result =
                    DwmGetWindowAttribute(handle, cornerPreference, &preference, sizeof(preference));
                QCOMPARE(result, S_OK);
                QCOMPARE(preference, DWORD(2));
            }
        };
        checkCorners();
        RECT r{};
        QVERIFY(GetClientRect(hwnd, &r));
        QVERIFY(r.right > 300 && r.bottom > 200);
        auto hit = [&](int x, int y) {
            POINT pt{x, y};
            if (!ClientToScreen(hwnd, &pt))
                return int(HTERROR);
            return int(SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y)));
        };
        QCOMPARE(hit(1, 1), int(HTTOPLEFT));
        QCOMPARE(hit(r.right - 2, r.bottom - 2), int(HTBOTTOMRIGHT));
        QCOMPARE(hit(r.right - 2, r.bottom / 2), int(HTRIGHT));
        QCOMPARE(hit(r.right - 2, 1), int(HTTOPRIGHT));
        QCOMPARE(hit(1, r.bottom - 2), int(HTBOTTOMLEFT));
        QCOMPARE(hit(1, r.bottom / 2), int(HTLEFT));
        QCOMPARE(hit(r.right / 2, 1), int(HTTOP));
        QCOMPARE(hit(r.right / 2, r.bottom - 2), int(HTBOTTOM));
        QCOMPARE(hit(100, 20), int(HTCLIENT));
        RECT frame{};
        QVERIFY(GetWindowRect(hwnd, &frame));
        QCOMPARE(frame.right - frame.left, r.right);
        QCOMPARE(frame.bottom - frame.top, r.bottom);
        const QSize initial = w.size();
        auto viewSize = w.centralWidget()->size();
        w.resize(850, 565);
        QCOMPARE(w.size(), QSize(850, 565));
        QVERIFY(w.centralWidget()->width() < viewSize.width());
        QVERIFY(w.centralWidget()->height() < viewSize.height());
        w.resize(initial);
        QCOMPARE(w.centralWidget()->size(), viewSize);
        auto header = w.menuWidget();
        QVERIFY(!w.windowIcon().isNull());
        QVERIFY(header->findChildren<QLabel *>(Qt::FindDirectChildrenOnly).isEmpty());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(header->grab().save("station-title.png"));
        auto menu = header->findChild<QMenuBar *>();
        QVERIFY(menu);
        QCOMPARE(menu->x(), header->layout()->contentsMargins().left());
        QCOMPARE(menu->actions().size(), 3);
        QVERIFY(header->height() < 50);
        QCOMPARE(w.statusBar()->height(), 32);
        QVERIFY(!w.statusBar()->findChild<QObject *>("softwareSettings"));
        auto settings = w.findChild<QMenu *>("settingsMenu");
        QVERIFY(settings && settings->title() == "软件设置");
        const auto actions = settings->actions();
        auto theme = std::find_if(actions.cbegin(), actions.cend(),
                                  [](QAction *a) { return a->text() == "深色模式"; });
        QVERIFY(theme != actions.cend() && (*theme)->isChecked());
        (*theme)->trigger();
        QVERIFY(!(*theme)->isChecked());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            w.grab().save("windows-light.png");
        QVERIFY(w.palette().window().color().lightness() > 160);
        auto maximize = header->findChild<QAbstractButton *>("maximizeWindow");
        QVERIFY(maximize);
        maximize->click();
        QVERIFY(w.isMaximized());
        QCOMPARE(hit(1, 1), int(HTCLIENT));
        maximize->click();
        QVERIFY(!w.isMaximized());
        QVERIFY(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME);
        QCOMPARE(hit(1, 1), int(HTTOPLEFT));
        checkCorners();
        QVERIFY(w.close());
    }
};
QTEST_MAIN(FrameTests)
#include "frame_tests.moc"
