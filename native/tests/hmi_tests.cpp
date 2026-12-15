#include "window.h"
#include "hmi.h"
#include "board.h"
#include "projects.h"
#include "protocol.h"
#include "panels.h"
#include <QMessageBox>
#include <QMenu>
#include <QMenuBar>
#include <QQuickWidget>
#include <QQuickItem>
#include <QtTest>

using namespace ps;
class HmiTests : public QObject {
    Q_OBJECT
    static QQuickItem *visibleItem(QQuickItem *root, const QString &name) {
        if (!root || !root->isVisible())
            return nullptr;
        if (root->objectName() == name)
            return root;
        for (auto child : root->childItems())
            if (auto found = visibleItem(child, name))
                return found;
        return nullptr;
    }
  private slots:
    void switchInterfaces() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.resize(1080, 700);
        w.show();
        w.action("demo");
        w.action("createBoard");
        auto board = w.findChild<Board *>();
        auto panels = w.findChild<Panels *>();
        auto surface = w.findChild<QQuickWidget *>("workbench");
        auto bar = w.findChild<QMenuBar *>();
        auto view = w.findChild<QMenu *>("viewMenu");
        auto menu = w.findChild<QMenu *>("hmiSwitcher");
        QVERIFY(board && panels && surface && bar && view && menu);
        QCOMPARE(menu->title(), "切换界面");
        QVERIFY(view->actions().contains(menu->menuAction()));
        for (auto item : view->actions())
            QVERIFY(item->text() != "切换布局");
        auto button = [&] { return visibleItem(surface->rootObject(), "hmiSwitcherButton"); };
        QTRY_VERIFY(button() && button()->width() > 0);
        const QString first = board->title();
        board->edit(true);
        QVERIFY(!button() && !menu->isEnabled());
        QVERIFY(board->save("电机调试"));
        QTRY_VERIFY(button() && menu->isEnabled());
        QTRY_COMPARE(button()->property("text").toString(), "电机调试");
        const QJsonObject custom{{"name", "温度监控.qml"}, {"source", "import QtQuick\nItem {}"}};
        panels->setProjectData({{"selected", 0}, {"components", true}, {"interfaces", QJsonArray{custom}}});
        auto openButton = [&] {
            QVERIFY(button());
            QVERIFY(!surface->grabFramebuffer().isNull());
            QTest::mouseClick(surface, Qt::LeftButton, Qt::NoModifier,
                              button()->mapToScene(button()->boundingRect().center()).toPoint());
            QTRY_VERIFY(menu->isVisible());
            int checked = 0;
            for (auto action : menu->actions())
                checked += action->isChecked();
            QCOMPARE(checked, 1);
        };
        auto select = [&](int row) {
            auto action = menu->actions().value(row);
            QVERIFY(action && action->isCheckable());
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(action).center());
            QTRY_VERIFY(!menu->isVisible());
        };
        openButton();
        QCOMPARE(menu->actions().size(), 6);
        QCOMPARE(menu->actions().at(0)->text(), first);
        QVERIFY(menu->actions().at(1)->isChecked());
        QVERIFY(menu->actions().at(2)->isSeparator());
        QCOMPARE(menu->actions().at(3)->text(), "驱动仪表\tQML");
        QCOMPARE(menu->actions().at(5)->text(), "温度监控\tQML");
        select(0);
        QCOMPARE(board->current(), 0);
        QTRY_COMPARE(button()->property("text").toString(), first);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(220);
            QVERIFY(w.grab().save("hmi-workspace.png"));
        }
        openButton();
        QVERIFY(menu->actions().at(0)->isChecked());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(menu->grab().save("hmi-switcher.png"));
        select(3);
        QCOMPARE(panels->current(), 1);
        QVERIFY2(panels->loaded(), qPrintable(panels->error()));
        QTRY_COMPARE(button()->property("text").toString(), "驱动仪表");
        QVERIFY(!w.findChild<QAction *>("boardEdit")->isEnabled());
        QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, bar->actionGeometry(view->menuAction()).center());
        QTRY_VERIFY(view->isVisible());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(view->grab().save("hmi-view.png"));
        view->setActiveAction(menu->menuAction());
        QTest::keyClick(view, Qt::Key_Right);
        QTRY_VERIFY(menu->isVisible());
        QVERIFY(menu->actions().at(3)->isChecked());
        select(1);
        QCOMPARE(panels->current(), 0);
        QCOMPARE(board->title(), "电机调试");
        QVERIFY(w.findChild<QAction *>("boardEdit")->isEnabled());
        // A declined trust prompt must leave the selected component page intact.
        auto chooseImported = [&](QMessageBox::StandardButton answer) {
            openButton();
            QTimer reply;
            connect(&reply, &QTimer::timeout, &w, [answer] {
                if (auto prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    if (auto button = prompt->button(answer))
                        button->click();
                    else
                        prompt->reject();
                }
            });
            reply.start(20);
            select(5);
        };
        chooseImported(QMessageBox::Cancel);
        QCOMPARE(panels->current(), 0);
        QCOMPARE(button()->property("text").toString(), "电机调试");
        chooseImported(QMessageBox::Yes);
        QVERIFY2(panels->loaded(), qPrintable(panels->error()));
        QCOMPARE(panels->current(), 3);
        QCOMPARE(button()->property("text").toString(), "温度监控");
        QCOMPARE(panels->projectData()["interfaces"][0]["name"].toString(), "温度监控.qml");
        openButton();
        QVERIFY(menu->actions().at(5)->isChecked());
        select(0);
        QCOMPARE(panels->current(), 0);
        QCOMPARE(board->title(), first);
        w.toggleFullScreen();
        QTRY_VERIFY(!button());
        w.toggleFullScreen();
        QTRY_VERIFY(button());
        w.go(0);
        QVERIFY(!button());
        QVERIFY(w.close());
    }

    void actionsAndTimers() {
        QTemporaryDir dir;
        QTcpServer available;
        QVERIFY(available.listen(QHostAddress::LocalHost, 0));
        ProjectFiles project;
        Device &device = project.device;
        device = Device::example();
        device.transport = "tcp";
        device.host = "127.0.0.1";
        device.port = available.serverPort();
        available.close();
        device.slave = true;
        QString error;
        const auto entry = dir.filePath("HMI/HMI.psproj");
        QVERIFY2(project.create(entry, error), qPrintable(error));
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            w.show();
            QVERIFY(w.openProject(entry));
            w.action("createBoard");
            auto board = w.findChild<Board *>();
            auto hmi = w.findChild<Hmi *>();
            QVERIFY(board && hmi);
            const auto key = device.groups.first().points.first().key;
            board->edit(true);
            QVariantMap action{{"kind", "button"}, {"key", key}, {"writeValue", "1"}, {"caption", "启动"}};
            QVERIFY(board->put(-1, action));
            action["writeValue"] = "oops";
            QVERIFY(!board->put(-1, action));
            action["kind"] = "timer";
            action["writeValue"] = "2";
            action["writeOnFinish"] = true;
            action["seconds"] = 1;
            QVERIFY(board->put(-1, action));
            QVERIFY(board->put(-1, {{"kind", "timer"}, {"title", "提醒"}, {"seconds", 1}}));
            QVERIFY(!hmi->command(0, "press"));
            QVERIFY2(board->save("操作"), qPrintable(board->error()));
            QVERIFY(hmi->timers().isEmpty());
            QVERIFY(!hmi->command(1, "start"));
            w.action("toggle");
            auto ch = w.findChild<Channel *>();
            QVERIFY(ch && w.running());
            QSignalSpy written(ch, &Channel::written);
            QSignalSpy notices(hmi, &Hmi::notice);
            QVERIFY(!hmi->command(-1, "press"));
            auto surface = w.findChild<QQuickWidget *>("workbench");
            QVERIFY(surface);
            auto root = surface->rootObject();
            QTRY_VERIFY(visibleItem(root, "hmiNoticeDismiss"));
            QVERIFY(!surface->grabFramebuffer().isNull());
            auto dismiss = visibleItem(root, "hmiNoticeDismiss");
            QTest::mouseClick(surface, Qt::LeftButton, Qt::NoModifier,
                              dismiss->mapToScene(dismiss->boundingRect().center()).toPoint());
            QTRY_VERIFY(!visibleItem(root, "hmiNoticeDismiss"));
            QTRY_VERIFY(visibleItem(root, "hmiPress0") && visibleItem(root, "hmiPress0")->isEnabled());
            QVERIFY(!surface->grabFramebuffer().isNull());
            auto press = visibleItem(root, "hmiPress0");
            QTest::mouseClick(surface, Qt::LeftButton, Qt::NoModifier,
                              press->mapToScene(press->boundingRect().center()).toPoint());
            QCOMPARE(written.size(), 1);
            QVERIFY(hmi->command(1, "start"));
            QVERIFY(!hmi->command(1, "start"));
            QVERIFY(hmi->command(1, "pause"));
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                w.resize(1280, 760);
                QTest::qWait(250);
                QVERIFY(w.grab().save("hmi.png"));
            }
            QTest::qWait(1100);
            QCOMPARE(written.size(), 1);
            QVERIFY(hmi->command(1, "start"));
            QVERIFY(hmi->command(2, "start"));
            const int original = w.deviceId();
            w.action("demo");
            QVERIFY(original != w.deviceId());
            QVERIFY(hmi->timers().isEmpty());
            QTRY_COMPARE(written.size(), 2);
            QTRY_COMPARE(notices.size(), 2);
            w.action("toggle");
            QVERIFY(w.navigate(original, 1));
            QVERIFY(hmi->command(2, "reset"));
            QVERIFY(hmi->command(1, "start"));
            w.findChild<Panels *>()->setProjectData({});
            QVERIFY(hmi->timers().isEmpty());
            w.action("createBoard");
            QVERIFY(hmi->command(1, "start"));
            w.action("toggle");
            QVERIFY(hmi->timers().isEmpty());
            QTest::qWait(1150);
            QCOMPARE(written.size(), 2);
            QVERIFY(w.close());
        }
        Window restored(dir.path());
        QVERIFY2(restored.initialize(error), qPrintable(error));
        auto board = restored.findChild<Board *>();
        QCOMPARE(board->tiles().size(), 3);
        QCOMPARE(board->tiles()[0].toMap()["caption"].toString(), QString("启动"));
        QVERIFY(board->tiles()[1].toMap()["writeOnFinish"].toBool());
        QVERIFY(restored.findChild<Hmi *>()->timers().isEmpty());
        QVERIFY(restored.close());
    }
    void firmwarePage() {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath("firmware")));
        QFile image(dir.filePath("firmware/demo.bin"));
        QVERIFY(image.open(QIODevice::WriteOnly));
        QCOMPARE(image.write("test"), 4);
        image.close();
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        w.action("demo");
        w.action("toggle");
        auto surface = w.findChild<QQuickWidget *>("workbench");
        QVERIFY(surface);
        auto root = surface->rootObject();
        auto rail = w.findChild<QQuickWidget *>("projectRail");
        QVERIFY(rail && rail->isVisible());
        auto nav = rail->rootObject();
        QTRY_VERIFY(visibleItem(nav, "nav5") && visibleItem(nav, "nav5")->width() > 0);
        QVERIFY(!rail->grabFramebuffer().isNull());
        auto link = visibleItem(nav, "nav5");
        QTest::mouseClick(rail, Qt::LeftButton, Qt::NoModifier,
                          link->mapToScene(link->boundingRect().center()).toPoint());
        QCOMPARE(w.pageIndex(), 5);
        QCOMPARE(w.pageTitles().at(5), QString("固件"));
        QCOMPARE(w.firmwareFiles().size(), 1);
        auto info = w.firmwareInfo("demo.bin");
        QCOMPARE(info["bytes"].toInt(), 4);
        QCOMPARE(info["sha256"].toString().size(), 64);
        QVERIFY(!w.firmwareStatus().value("reason").toString().isEmpty());
        QTRY_VERIFY(visibleItem(root, "firmwarePage"));
        QVERIFY(visibleItem(root, "firmwareStart") && !visibleItem(root, "firmwareStart")->isEnabled());
        QCOMPARE(visibleItem(root, "firmwarePage")->property("selectedFile").toString(), QString("demo.bin"));
        for (auto action : w.findChild<QMenuBar *>()->actions())
            QVERIFY(!action->text().contains("固件"));
        // The second project is an isolated TCP target. Exercise the actual page, modal and
        // IAP acknowledgements, then switch to the first project while the transfer is in flight.
        const int demo = w.deviceId();
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        ProjectFiles project;
        project.device = Device::example();
        project.device.name = "升级测试台";
        project.device.host = "127.0.0.1";
        project.device.port = server.serverPort();
        project.device.transport = "tcp";
        project.device.slaveId = 7;
        project.page = 5;
        const auto entry = dir.filePath("Bench/Bench.psproj");
        QVERIFY2(project.create(entry, error), qPrintable(error));
        QVERIFY(w.openProject(entry));
        const int target = w.deviceId();
        QVERIFY(target != demo);
        QCOMPARE(w.pageIndex(), 5);
        QTRY_VERIFY(visibleItem(root, "firmwareUnit"));
        QCOMPARE(visibleItem(root, "firmwareUnit")->property("text").toString(), QString("7"));
        QTRY_VERIFY(visibleItem(root, "firmwareStart") && visibleItem(root, "firmwareStart")->isEnabled());
        QVERIFY(!surface->grabFramebuffer().isNull());
        auto start = visibleItem(root, "firmwareStart");
        QTimer::singleShot(80, &w, [] {
            if (auto prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                if (prompt->text().contains("升级测试台") && prompt->text().contains("站 7") &&
                    prompt->text().contains("demo.bin"))
                    prompt->button(QMessageBox::Yes)->click();
                else
                    prompt->reject();
            }
        });
        QTest::mouseClick(surface, Qt::LeftButton, Qt::NoModifier,
                          start->mapToScene(start->boundingRect().center()).toPoint());
        QTRY_VERIFY(server.hasPendingConnections());
        auto socket = server.nextPendingConnection();
        QVERIFY(w.navigate(demo, 5));
        QCOMPARE(w.firmwareStatus()["device_id"].toInt(), target);
        QCOMPARE(w.firmwareStatus()["slave_id"].toInt(), 7);
        QVERIFY(visibleItem(root, "firmwarePage")->property("busy").toBool());
        QVERIFY(!visibleItem(root, "firmwarePage")->property("thisProject").toBool());
        QByteArray buffer;
        for (int cmd : {1, 2, 3}) {
            QTRY_VERIFY(socket->bytesAvailable() >= 10);
            buffer += socket->readAll();
            mb::Frame frame;
            QCOMPARE(mb::take(buffer, false, true, frame), mb::Result::Ok);
            QCOMPARE(frame.unit, 7);
            QCOMPARE(int(frame.pdu.at(1)), cmd);
            if (cmd == 2)
                QCOMPARE(frame.pdu.mid(4), QByteArray("test"));
            frame.pdu = frame.pdu.first(2) + char(0);
            socket->write(mb::pack(frame, false));
        }
        QTRY_COMPARE(w.firmwareStatus()["state"].toString(), QString("completed"));
        QCOMPARE(w.firmwareStatus()["progress"].toInt(), 100);
        QVERIFY(!visibleItem(root, "firmwarePage")->property("showProgress").toBool());
        QVERIFY(w.navigate(target, 5));
        QVERIFY(visibleItem(root, "firmwarePage")->property("showProgress").toBool());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            w.resize(1280, 760);
            QTest::qWait(250);
            QVERIFY(w.grab().save("firmware.png"));
        }
        QVERIFY(w.close());
    }
};
QTEST_MAIN(HmiTests)
#include "hmi_tests.moc"
