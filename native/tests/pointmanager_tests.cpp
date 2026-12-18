#include "editor.h"
#include "projectfiles.h"
#include "pointmanager.h"
#include "window.h"
#include <QtTest>
#include <QtWidgets>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>

using namespace ps;

namespace {
void inDialog(std::function<void(QDialog *)> fn) {
    QTimer::singleShot(50, qApp, [fn] {
        QPointer<QDialog> dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(dlg);
        auto cleanup = qScopeGuard([&] {
            if (dlg && dlg->isVisible())
                dlg->reject();
        });
        fn(dlg);
    });
}

Device sample() {
    auto d = Device::example();
    d.groups.first().points[1].alarms << Rule{">=", "转速过高", 3000};
    Group g;
    g.name = "控制参数";
    g.start = 0x1000;
    g.count = 4;
    Point p;
    p.name = "目标转速";
    p.type = "uint32";
    p.address = g.start;
    g.points << p;
    p.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    p.name = "工作模式";
    p.type = "uint16";
    p.address += 3;
    g.points << p;
    d.groups << g;
    return d;
}

QQuickItem *visibleItem(QQuickItem *root, const QString &name) {
    if (!root || !root->isVisible())
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (auto child : root->childItems())
        if (auto result = visibleItem(child, name))
            return result;
    return nullptr;
}
} // namespace

class PointManagerTests : public QObject {
    Q_OBJECT
  private slots:
    void insertDelete() {
        auto d = sample();
        const auto original = d.groups.last().points;
        PointManager manager(d, original.last().key, nullptr);
        manager.resize(980, 510);
        manager.show();
        auto groups = manager.findChild<QListWidget *>("groupList");
        auto table = manager.findChild<QTableWidget *>("pointTable");
        auto filter = manager.findChild<QLineEdit *>("pointFilter");
        auto button = [&](QString id) { return manager.findChild<QPushButton *>(id); };
        QVERIFY(groups && table && filter);
        QCOMPARE(groups->currentRow(), 1);
        QCOMPARE(table->currentRow(), 1);
        inDialog([](QDialog *dlg) {
            QCOMPARE(dlg->findChild<QLineEdit *>("addressInput")->text(), "4098");
            dlg->findChild<QLineEdit *>("pointName")->setText("刚插入");
            dlg->findChild<QPushButton *>("primary")->click();
        });
        button("insertAbove")->click();
        const auto inserted = manager.groups().last().points;
        QCOMPARE(inserted.size(), 3);
        QCOMPARE(inserted.first().key, original.first().key);
        QCOMPARE(inserted.last().key, original.last().key);
        QCOMPARE(inserted.at(1).address, 0x1002);
        QVERIFY(inserted.at(1).key != original.first().key && inserted.at(1).key != original.last().key);
        QCOMPARE(table->currentRow(), 1);
        filter->setText("不存在");
        QVERIFY(!button("removePoint")->isEnabled());
        QVERIFY(!button("insertAbove")->isEnabled());
        filter->setText("0x1002");
        QCOMPARE(table->currentRow(), 1);
        inDialog([](QDialog *dlg) { dlg->reject(); });
        button("removePoint")->click();
        QCOMPARE(table->rowCount(), 3);
        inDialog([](QDialog *dlg) {
            auto question = qobject_cast<QMessageBox *>(dlg);
            QVERIFY(question && question->text().contains("刚插入") && question->text().contains("0x1002"));
            question->findChild<QPushButton *>("confirmRemoval")->click();
        });
        button("removePoint")->click();
        QCOMPARE(manager.groups().last().count, 4);
        QCOMPARE(manager.groups().last().points.size(), 2);
        QVERIFY(!button("removePoint")->isEnabled());
        filter->clear();
        table->selectRow(0);
        inDialog([](QDialog *dlg) { dlg->findChild<QPushButton *>("primary")->click(); });
        button("insertBelow")->click();
        QCOMPARE(table->currentRow(), 1);
        QCOMPARE(manager.groups().last().points.at(1).address, 0x1002);
        groups->setCurrentRow(0);
        QCOMPARE(table->rowCount(), 4);
        filter->setText("电机");
        QCOMPARE(table->currentRow(), 1);
        manager.activateWindow();
        table->setFocus(Qt::MouseFocusReason);
        QTRY_VERIFY(table->hasFocus());
        inDialog([](QDialog *dlg) {
            auto confirm = dlg->findChild<QPushButton *>("confirmRemoval");
            QVERIFY(confirm);
            confirm->click();
        });
        QTest::keyClick(table, Qt::Key_Delete);
        QCOMPARE(manager.groups().first().points.at(1).key, d.groups.first().points.at(2).key);
        QCOMPARE(manager.groups().first().points.at(1).address, 0x3002);
        QCOMPARE(manager.groups().first().points.size(), 3);
        QCOMPARE(manager.groups().size(), 2);
        QCOMPARE(d.groups.first().points.size(), 4);
    }
    void deviceForm() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto d = sample();
        d.name = "新工程";
        d.transport = "rtu";
        d.path = "COM3";
        d.interval = d.timeout = 1000;
        inDialog([&](QDialog *dlg) {
            auto tabs = dlg->findChild<QTabWidget *>();
            auto form = dlg->findChild<QWidget *>("connectionForm");
            QVERIFY(tabs && form);
            auto field = [form](QString caption) -> QWidget * {
                for (auto label : form->findChildren<QLabel *>())
                    if (label->text() == caption)
                        return label->buddy();
                return nullptr;
            };
            auto snapshot = [dlg](QString file) {
                QTest::qWait(50);
                if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                    QVERIFY(dlg->grab().save(file + ".png"));
            };
            auto aligned = [form] {
                QSet<int> columns;
                for (auto label : form->findChildren<QLabel *>()) {
                    auto input = label->buddy();
                    if (!input)
                        continue;
                    QCOMPARE(label->isVisible(), input->isVisible());
                    if (!input->isVisible())
                        continue;
                    QCOMPARE(label->geometry().center().y(), input->geometry().center().y());
                    QVERIFY(input->width() >= 160 && input->width() <= 300);
                    QVERIFY(form->rect().contains(input->mapTo(form, input->rect().bottomRight())));
                    columns.insert(input->x());
                }
                QCOMPARE(columns.size(), 2);
            };
            auto role = qobject_cast<QComboBox *>(field("设备角色"));
            auto transport = qobject_cast<QComboBox *>(field("连接方式"));
            auto baud = qobject_cast<QSpinBox *>(field("波特率"));
            QVERIFY(role && transport && baud);
            snapshot("device-rtu");
            aligned();
            const int left = transport->x(), right = role->x();
            QVERIFY(baud->isVisible() && !field("端口")->isVisible());
            baud->setValue(57600);
            dlg->resize(1440, 720);
            snapshot("device-wide");
            aligned();
            tabs->setCurrentIndex(1);
            snapshot("device-strategy");
            auto mode = tabs->currentWidget()->findChild<QComboBox *>();
            QVERIFY(mode && mode->width() <= 260);
            for (auto spin : tabs->currentWidget()->findChildren<QSpinBox *>())
                QCOMPARE(spin->width(), mode->width());
            tabs->setCurrentIndex(0);
            role->setCurrentIndex(1);
            transport->setCurrentIndex(0);
            dlg->resize(660, 530);
            snapshot("device-tcp-slave");
            aligned();
            QCOMPARE(transport->x(), left);
            QCOMPARE(role->x(), right);
            QVERIFY(!tabs->isTabVisible(1) && !baud->isVisible() && field("端口")->isVisible());
            QVERIFY(field("从站地址")->isVisible() && !field("响应超时 (ms)")->isVisible());
            QVERIFY(!field("采集周期 (ms)")->isVisible());
            role->setCurrentIndex(0);
            transport->setCurrentIndex(2);
            snapshot("device-demo");
            QVERIFY(!field("串口")->isVisible() && !field("端口")->isVisible());
            transport->setCurrentIndex(1);
            w.action("theme");
            snapshot("device-light");
            aligned();
            tabs->setCurrentWidget(dlg->findChild<QWidget *>("pointManager"));
            auto table = dlg->findChild<QTableWidget *>("pointTable");
            QVERIFY(table && table->isVisible());
            const int height = table->height();
            dlg->resize(dlg->width(), dlg->height() + 120);
            QTRY_COMPARE(table->height(), height + 120);
            snapshot("device-points");
            tabs->setCurrentIndex(0);
            dlg->findChild<QPushButton *>("primary")->click();
        });
        QVERIFY(editDevice(&w, d));
        QCOMPARE(d.transport, "rtu");
        QCOMPARE(d.path, "COM3");
        QCOMPARE(d.baud, 57600);
    }
    void pointDialogUsesAvailableHeight() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto d = sample();
        auto &group = d.groups.first();
        while (group.count < 14) {
            Point p;
            p.address = group.start + group.count++;
            p.name = QString("寄存器 %1").arg(p.address);
            group.points << p;
        }
        inDialog([](QDialog *dlg) {
            auto list = dlg->findChild<QListWidget *>("groupList");
            auto table = dlg->findChild<QTableWidget *>("pointTable");
            auto buttons = dlg->findChild<QDialogButtonBox *>();
            QVERIFY(list && table && buttons);
            QCOMPARE(table->rowCount(), 14);
            dlg->resize(1040, 520);
            QTest::qWait(40);
            const int smallHeight = dlg->height();
            const int listHeight = list->viewport()->height();
            const int tableHeight = table->viewport()->height();
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                QVERIFY(dlg->grab().save("point-dialog-small.png"));
            dlg->resize(1040, 828);
            QTest::qWait(40);
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                QVERIFY(dlg->grab().save("point-dialog-tall.png"));
            const int growth = dlg->height() - smallHeight;
            QVERIFY(growth > 0);
            QCOMPARE(list->viewport()->height() - listHeight, growth);
            QCOMPARE(table->viewport()->height() - tableHeight, growth);
            QCOMPARE(buttons->geometry().bottom(), dlg->layout()->contentsRect().bottom());
            dlg->resize(1040, smallHeight);
            QTRY_COMPARE(table->viewport()->height(), tableHeight);
            QCOMPARE(list->viewport()->height(), listHeight);
        });
        QVERIFY(!editPoints(&w, d, {}));
    }
    void groupReadStrategy() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto g = sample().groups.first();
        Device device;
        device.transport = "rtu";
        g.count = 70;
        inDialog([](QDialog *dialog) {
            auto *mode = dialog->findChild<QComboBox *>("frameStrategy");
            auto *limit = dialog->findChild<QSpinBox *>("frameLimit");
            auto *preview = dialog->findChild<QLabel *>("framePreview");
            QVERIFY(mode && limit && preview);
            QVERIFY(mode->isVisible() && !limit->isVisible());
            QVERIFY(preview->text().startsWith("1 帧"));
            mode->setCurrentIndex(1);
            QVERIFY(limit->isVisible());
            QCOMPARE(limit->maximum(), 125);
            limit->setValue(32);
            QVERIFY(preview->text().contains("32 + 32 + 6"));
            auto *gapMode = dialog->findChild<QComboBox *>("chunkGapMode");
            auto *gap = dialog->findChild<QSpinBox *>("chunkGap");
            QVERIFY(gapMode && gap && !gap->isVisible());
            QVERIFY(gapMode->currentText().contains("跟随工程 · 20 ms"));
            gapMode->setCurrentIndex(1);
            QVERIFY(gap->isVisible());
            gap->setValue(0);
            QVERIFY(preview->text().contains("间隔 4 ms"));
            gap->setValue(12);
            QVERIFY(preview->text().contains("间隔 12 ms"));
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                QTest::qWait(60);
                QVERIFY(dialog->grab().save("group-chunk-gap.png"));
            }
            dialog->findChild<QPushButton *>("primary")->click();
        });
        QVERIFY(editGroup(&w, g, device));
        QCOMPARE(g.frameLimit, 32);
        QCOMPARE(g.chunkGap, 12);
        device.pollMode = "step";
        inDialog([](QDialog *dialog) {
            auto *mode = dialog->findChild<QComboBox *>("frameStrategy");
            auto *limit = dialog->findChild<QSpinBox *>("frameLimit");
            QVERIFY(limit->isVisible() && limit->value() == 32);
            auto *gap = dialog->findChild<QSpinBox *>("chunkGap");
            QVERIFY(gap->isVisible() && gap->value() == 12);
            dialog->findChild<QComboBox *>("chunkGapMode")->setCurrentIndex(0);
            QVERIFY(!gap->isVisible());
            QVERIFY(dialog->findChild<QLabel *>("framePreview")->text().contains("间隔 1000 ms"));
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                QTest::qWait(60);
                QVERIFY(dialog->grab().save("group-chunk-inherit.png"));
            }
            mode->setCurrentIndex(0);
            QVERIFY(!limit->isVisible());
            dialog->findChild<QPushButton *>("primary")->click();
        });
        QVERIFY(editGroup(&w, g, device));
        QCOMPARE(g.frameLimit, 0);
        QCOMPARE(g.chunkGap, -1);
        device.pollMode = "cycle";
        g.fc = 1;
        g.count = 2001;
        inDialog([](QDialog *dialog) {
            QCOMPARE(dialog->findChild<QSpinBox *>("frameLimit")->maximum(), 2000);
            QVERIFY(dialog->findChild<QLabel *>("framePreview")->text().contains("2000 + 1 位"));
        });
        QVERIFY(!editGroup(&w, g, device));
        device.slave = true;
        inDialog([](QDialog *dialog) {
            QVERIFY(!dialog->findChild<QComboBox *>("frameStrategy")->isVisible());
            QVERIFY(!dialog->findChild<QComboBox *>("chunkGapMode")->isVisible());
            QVERIFY(!dialog->findChild<QSpinBox *>("chunkGap")->isVisible());
            QVERIFY(!dialog->findChild<QLabel *>("framePreview")->isVisible());
        });
        QVERIFY(!editGroup(&w, g, device));
    }
    void enableDisabledGroup() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto d = sample();
        const auto enabled = d.json();
        const auto key = d.groups.last().points.first().key;
        d.groups.last().enabled = false;
        inDialog([](QDialog *manager) {
            QCOMPARE(manager->findChild<QListWidget *>("groupList")->currentRow(), 1);
            inDialog([](QDialog *group) {
                auto *toggle = group->findChild<QCheckBox *>();
                QVERIFY(toggle && toggle->isVisible() && !toggle->isChecked());
                QCOMPARE(toggle->text(), "启用该组");
                toggle->click();
                if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                    QVERIFY(group->grab().save("enable-group.png"));
                group->findChild<QPushButton *>("primary")->click();
            });
            manager->findChild<QPushButton *>("editGroup")->click();
            manager->findChild<QPushButton *>("primary")->click();
        });
        QVERIFY(editPoints(&w, d, key));
        QCOMPARE(d.json(), enabled);
    }
    void expandAndCancel() {
        auto d = sample();
        d.transport = "tcp";
        const auto firstKey = d.groups.first().points.first().key;
        const auto original = d.json();
        auto append = [](QDialog *dlg) {
            inDialog([](QDialog *editor) {
                QCOMPARE(editor->findChild<QLineEdit *>("addressInput")->text(), "12292");
                editor->findChild<QLineEdit *>("addressInput")->setText("0x3004");
                editor->findChild<QComboBox *>("pointType")->setCurrentText("float32");
                auto notice = editor->findChild<QLabel *>("rangeNotice");
                QVERIFY(notice->isVisible() && notice->text().contains("0x3005"));
                auto save = editor->findChild<QPushButton *>("primary");
                QVERIFY(save->text().contains("扩展"));
                save->click();
            });
            dlg->findChild<QPushButton *>("addPoint")->click();
            QCOMPARE(dlg->findChild<QTableWidget *>("pointTable")->rowCount(), 5);
        };
        inDialog(append);
        QVERIFY(!editPoints(nullptr, d, {}));
        QCOMPARE(d.json(), original);
        inDialog([&](QDialog *dlg) {
            append(dlg);
            QVERIFY(!dlg->findChild<QWidget *>("connectionForm"));
            dlg->findChild<QPushButton *>("primary")->click();
        });
        QVERIFY(editPoints(nullptr, d, {}));
        QVERIFY(d.path.isEmpty());
        QCOMPARE(d.groups.first().points.first().key, firstKey);
        QCOMPARE(d.groups.first().count, 6);
        QCOMPARE(d.groups.first().points.last().address, 0x3004);
        QCOMPARE(d.groups.first().points.last().type, "float32");
        QVERIFY(d.validate().isEmpty());
        QCOMPARE(Device::parse(d.json()).json(), d.json());
    }
    void communication() {
        QTemporaryDir dir;
        QString error;
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        w.action("demo");
        const int other = w.deviceId();
        QPointer<Channel> demo = w.findChild<Channel *>();
        QVERIFY(demo && demo->running());
        QTcpServer firstPort, secondPort;
        QVERIFY(firstPort.listen(QHostAddress::LocalHost));
        QVERIFY(secondPort.listen(QHostAddress::LocalHost));
        const auto start = firstPort.serverPort();
        const auto target = secondPort.serverPort();
        ProjectFiles project;
        project.device = sample();
        project.device.name = "本机回环";
        project.device.transport = "tcp";
        project.device.slave = true;
        project.device.port = start;
        const auto entry = dir.filePath("本机回环/本机回环.psproj");
        QVERIFY2(project.create(entry, error), qPrintable(error));
        QVERIFY(w.openProject(entry));
        const int id = w.deviceId();
        QVERIFY(!w.running());
        firstPort.close();
        w.setProjectRunning(id, true);
        QVERIFY(w.running() && !w.hasFailure());
        QTcpSocket peer;
        peer.connectToHost(QHostAddress::LocalHost, start);
        QTRY_COMPARE(peer.state(), QAbstractSocket::ConnectedState);
        auto edit = [&](int port, bool save) {
            bool visited = false;
            inDialog([&](QDialog *dlg) {
                QCOMPARE(dlg->objectName(), "communicationSettings");
                QVERIFY(!dlg->findChild<QWidget *>("pointManager"));
                auto box = dlg->findChild<QSpinBox *>("tcpPort");
                QVERIFY(box && box->isVisible());
                auto tabs = dlg->findChild<QTabWidget *>();
                QVERIFY(tabs && !tabs->isTabVisible(1));
                QCOMPARE(box->value(),
                         w.endpoint().endsWith(QString::number(start)) ? int(start) : int(target));
                box->setValue(port);
                if (w.running()) {
                    QVERIFY(dlg->findChild<QLabel *>("connectionNotice")->isVisible());
                    if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                        QVERIFY(dlg->grab().save("communication-running.png"));
                }
                visited = true;
                if (save)
                    dlg->findChild<QPushButton *>("primary")->click();
            });
            w.action("communication");
            QVERIFY(visited);
        };
        edit(target, false);
        edit(start, true);
        QTest::qWait(60);
        QCOMPARE(peer.state(), QAbstractSocket::ConnectedState);
        secondPort.close();
        edit(target, true);
        QTRY_COMPARE(peer.state(), QAbstractSocket::UnconnectedState);
        QVERIFY(firstPort.listen(QHostAddress::LocalHost, start));
        QVERIFY(w.running() && !w.hasFailure());
        QCOMPARE(w.deviceId(), id);
        peer.connectToHost(QHostAddress::LocalHost, target);
        QTRY_COMPARE(peer.state(), QAbstractSocket::ConnectedState);
        ProjectFiles saved;
        QVERIFY2(saved.read(entry, error), qPrintable(error));
        QCOMPARE(saved.device.port, int(target));
        QCOMPARE(saved.device.groups.size(), project.device.groups.size());
        QVERIFY(saved.device.groups.first().points.first().key !=
                project.device.groups.first().points.first().key);
        w.setProjectRunning(id, false);
        edit(start, true);
        QVERIFY(!w.running());
        QVERIFY2(saved.read(entry, error), qPrintable(error));
        QCOMPARE(saved.device.port, int(start));
        QVERIFY(demo && demo->running());
        QVERIFY(w.choose(other));
        QVERIFY(w.running());
        QVERIFY(w.close());
    }
    void communicationCycle() {
        QTemporaryDir dir;
        QString error;
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        ProjectFiles project;
        project.device = sample();
        const auto entry = dir.filePath("模拟/模拟.psproj");
        QVERIFY2(project.create(entry, error), qPrintable(error));
        QVERIFY(w.openProject(entry));
        w.action("toggle");
        QPointer<Channel> initial = w.findChild<Channel *>();
        QVERIFY(initial && initial->running());
        inDialog([&](QDialog *dlg) {
            QVERIFY(!dlg->findChild<QWidget *>("pointManager"));
            auto interval = dlg->findChild<QSpinBox *>("pollInterval");
            QVERIFY(interval && interval->isVisible());
            interval->setValue(170);
            QVERIFY(initial->running());
            dlg->findChild<QPushButton *>("primary")->click();
        });
        w.action("communication");
        QVERIFY(!initial || !initial->running());
        QVERIFY(w.running());
        ProjectFiles saved;
        QVERIFY2(saved.read(entry, error), qPrintable(error));
        QCOMPARE(saved.device.interval, 170);
        QCOMPARE(saved.device.groups.first().points.first().key,
                 project.device.groups.first().points.first().key);

        // An external edit must not interrupt the working channel or overwrite the other copy.
        QFile file(entry);
        QVERIFY(file.open(QIODevice::Append));
        QCOMPARE(file.write("\n"), 1);
        file.close();
        QPointer<Channel> current;
        for (auto candidate : w.findChildren<Channel *>())
            if (candidate->running())
                current = candidate;
        QVERIFY(current);
        QString warning;
        inDialog([&](QDialog *dlg) {
            dlg->findChild<QSpinBox *>("pollInterval")->setValue(240);
            inDialog([&](QDialog *warningDialog) {
                auto message = qobject_cast<QMessageBox *>(warningDialog);
                QVERIFY(message);
                warning = message->text();
            });
            dlg->findChild<QPushButton *>("primary")->click();
        });
        w.action("communication");
        QVERIFY(warning.contains("原连接保持不变"));
        QVERIFY(current && current->running());
        inDialog([](QDialog *dlg) { QCOMPARE(dlg->findChild<QSpinBox *>("pollInterval")->value(), 170); });
        w.action("communication");
        QVERIFY2(saved.read(entry, error), qPrintable(error));
        QCOMPARE(saved.device.interval, 170);
        QVERIFY(w.close());
    }
    void entryAndSidebar() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto d = sample();
        QString error;
        {
            Config config;
            QVERIFY(config.open(dir.filePath("profiles.sqlite"), error));
            QVERIFY2(config.save(d, error), qPrintable(error));
        }
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        auto view = w.findChild<QQuickWidget *>("workbench");
        auto sidebar = w.findChild<QAbstractButton *>("sidebarToggle");
        auto rail = w.findChild<QQuickWidget *>("projectRail");
        QVERIFY(view && rail && sidebar && sidebar->isVisible());
        auto item = [&](QString id) { return visibleItem(view->quickWindow()->contentItem(), id); };
        const auto capture = qEnvironmentVariableIsSet("PS_SCREENSHOTS");
        QTRY_VERIFY(item("liveReading2") && item("liveReading2")->width() > 100);
        w.setSideWidth(249);
        const auto pos = sidebar->mapTo(&w, QPoint{});
        if (capture) {
            QTest::qWait(150);
            QVERIFY(w.grab().save("points-main.png"));
        }
        QTest::mouseClick(sidebar, Qt::LeftButton);
        QVERIFY(!w.hasSidebar() && sidebar->isVisible());
        QTRY_VERIFY(!rail->isVisible());
        QCOMPARE(sidebar->mapTo(&w, QPoint{}), pos);
        if (capture)
            QVERIFY(w.grab().save("points-collapsed.png"));
        QTest::mouseClick(sidebar, Qt::LeftButton);
        QVERIFY(w.hasSidebar());
        QTRY_VERIFY(rail->isVisible() && visibleItem(rail->rootObject(), "nav0"));
        QCOMPARE(w.sideWidth(), 249);
        auto click = [&](QString id, Qt::MouseButton btn) {
            auto target = item(id);
            if (!target)
                return false;
            QTest::mouseClick(view, btn, Qt::NoModifier,
                              target->mapToScene(target->boundingRect().center()).toPoint());
            return true;
        };
        QVERIFY(!view->grabFramebuffer().isNull());
        QVERIFY(click("liveReading2", Qt::RightButton));
        QTRY_VERIFY(item("liveMenuEdit") && item("liveMenuEdit")->width() > 120);
        bool opened = false;
        inDialog([&](QDialog *dlg) {
            auto table = dlg->findChild<QTableWidget *>("pointTable");
            QVERIFY(table && table->isVisible());
            QCOMPARE(table->currentRow(), 1);
            QCOMPARE(table->item(1, 0)->text(), "电机转速");
            opened = true;
            if (capture) {
                QVERIFY(dlg->grab().save("point-compact.png"));
                dlg->resize(1040, 670);
                QTest::qWait(60);
                QVERIFY(dlg->grab().save("point-manager.png"));
                inDialog([](QDialog *editor) { QVERIFY(editor->grab().save("point-insert.png")); });
                dlg->findChild<QPushButton *>("insertBelow")->click();
                inDialog([](QDialog *editor) { QVERIFY(editor->grab().save("point-edit.png")); });
                dlg->findChild<QPushButton *>("editPoint")->click();
            }
        });
        QVERIFY(click("liveMenuEdit", Qt::LeftButton));
        QVERIFY(opened);
        w.action("theme");
        opened = false;
        inDialog([&](QDialog *dlg) {
            auto table = dlg->findChild<QTableWidget *>("pointTable");
            QVERIFY(table && table->isVisible());
            opened = true;
            if (capture)
                QVERIFY(dlg->grab().save("point-manager-light.png"));
        });
        QVERIFY(click("managePoints", Qt::LeftButton));
        QVERIFY(opened);
    }
};
QTEST_MAIN(PointManagerTests)
#include "pointmanager_tests.moc"
