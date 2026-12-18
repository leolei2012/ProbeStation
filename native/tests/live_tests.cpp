#include "window.h"
#include "live.h"
#include "plot.h"
#include "projectfiles.h"
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QStatusBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QLabel>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QTcpServer>
#include <QtTest>
using namespace ps;

// Loader delegates and popup overlays live in the visual tree.
static QQuickItem *visualItem(QQuickWidget *view, const QString &name) {
    QList<QQuickItem *> pending{view->quickWindow()->contentItem()};
    while (!pending.isEmpty()) {
        auto current = pending.takeFirst();
        if (current->objectName() == name)
            return current;
        pending.append(current->childItems());
    }
    return nullptr;
}

class LiveTests : public QObject {
    Q_OBJECT
  private slots:
    void liveSeriesTimeRange() {
        LiveSeries series;
        Reading sample;
        sample.valid = true;
        const qint64 start = 1800000000000;
        // 200 ms polling gives 18,001 samples including both ends of the hour.
        for (int i = 0; i <= 18000; ++i) {
            sample.time = start + 200LL * i;
            sample.number = i == 55 ? 500 : i == 660 ? -20 : 1;
            sample.physical = sample.number * -.1;
            sample.valid = i != 755;
            series.append(sample);
        }
        QCOMPARE(series.latestTime(), start + 3600000);
        const auto hour = series.points(start, true);
        QCOMPARE(hour.first().x(), double(start));
        QCOMPARE(hour.last().x(), double(start + 3600000));
        QVERIFY(hour.contains(QPointF(start + 55 * 200, 500)));
        QVERIFY(hour.contains(QPointF(start + 660 * 200, -20)));
        QVERIFY(series.points(start, false).contains(QPointF(start + 55 * 200, -50)));
        QVERIFY(std::any_of(hour.cbegin(), hour.cend(), [](auto point) { return qIsNaN(point.y()); }));
        QVERIFY(std::is_sorted(hour.cbegin(), hour.cend(), [](auto a, auto b) { return a.x() < b.x(); }));
        QCOMPARE(series.points(start + 3000000, true).size(), 3001);
        QCOMPARE(series.points(start + 3590000, true).size(), 51);
        QVERIFY(series.points(start + 3600001, true).isEmpty());
        sample.time += 5000;
        series.append(sample);
        const auto resumed = series.points(start + 3600000, true);
        QCOMPARE(resumed.size(), 3);
        QVERIFY(qIsNaN(resumed.at(1).y()));
        sample.time = start;
        series.append(sample);
        QCOMPARE(series.points(start, false).size(), 1);
    }

    void continuousAndInterruptedTrace() {
        Plot plot;
        plot.setSize({900, 280});
        QImage image(900, 280, QImage::Format_ARGB32_Premultiplied);
        Trace line{"p", "温度", "°C", {{0, 10}, {4000, 10}, {5000, qQNaN()}, {6000, 10}, {10000, 10}}, Qt::red};
        plot.setLines({line}, false, true, 10000);
        QPainter painter(&image);
        plot.paint(&painter);
        painter.end();
        const auto area = plot.plotArea();
        auto red = [&](double fraction) {
            const auto color = image.pixelColor(qRound(area.left() + fraction * area.width()),
                                                qRound(area.center().y()));
            return color.red() > color.green() + 100;
        };
        QVERIFY(red(.2));
        QVERIFY(!red(.5));
        QVERIFY(red(.8));
    }

    void liveWindow() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        w.action("demo");
        auto live = w.findChild<Live *>();
        auto duration = w.findChild<QToolButton *>("liveWindow");
        auto more = w.findChild<QToolButton *>("liveMore");
        QVERIFY(live && duration && more);
        auto plot = live->currentPlot();
        QVERIFY(plot);
        QTRY_VERIFY(!plot->plotArea().isEmpty());
        QCOMPARE(plot->viewBounds().width(), 600000.);
        QCOMPARE(duration->text(), "10 分钟");
        auto menu = duration->menu();
        QVERIFY(menu);
        const auto options = menu->actions();
        QCOMPARE(options.size(), 9);
        int i = 0;
        for (int seconds : {10, 30, 60, 300, 600, 1800, 3600}) {
            auto option = options.at(i++);
            QCOMPARE(option->data().toInt(), seconds);
            option->trigger();
            QCOMPARE(live->windowSeconds(), seconds);
            QCOMPARE(plot->viewBounds().width(), seconds * 1000.);
            QVERIFY(option->isChecked());
        }
        QVERIFY(plot->setTickSpacing(5000, 25));
        QCOMPARE(plot->viewBounds().width(), 3600000.);
        QVERIFY(qFuzzyCompare(plot->tickSpacing().height(), 25.));
        options.last()->trigger();
        auto dialog = w.findChild<QDialog *>("customLiveWindow");
        QVERIFY(dialog);
        auto unit = dialog->findChild<QComboBox *>("liveDurationUnit");
        auto input = dialog->findChild<QLineEdit *>("liveDuration");
        auto buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(unit && input && buttons);
        unit->setCurrentIndex(1);
        input->setText("-1");
        buttons->button(QDialogButtonBox::Ok)->click();
        QVERIFY(dialog->isVisible());
        QCOMPARE(live->windowSeconds(), 3600);
        input->setText("1.5");
        buttons->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(live->windowSeconds(), 90);
        QCOMPARE(plot->viewBounds().width(), 90000.);
        QVERIFY(options.last()->isChecked());
        QTRY_VERIFY(!plot->plotArea().isEmpty());
        const auto p = plot->plotArea().center();
        QWheelEvent zoom(p, p, {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        plot->wheelEvent(&zoom);
        QVERIFY(plot->viewBounds().width() < 90000.);
        plot->resetView();
        QCOMPARE(plot->viewBounds().width(), 90000.);
        options.first()->trigger();
        const auto end = plot->viewBounds().right();
        QTRY_VERIFY(plot->viewBounds().right() > end);
        QCOMPARE(plot->viewBounds().width(), 10000.);
        auto snapshot = [&](QString name) {
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                QTest::qWait(180);
                QVERIFY(w.grab().save(name + ".png"));
            }
        };
        snapshot("live-window-wide");
        w.resize(800, 575);
        QTRY_VERIFY(more->isVisible());
        QVERIFY(duration->isVisible());
        QVERIFY(duration->geometry().right() < more->x());
        snapshot("live-window-narrow");
        w.action("toggle");
        QVERIFY(w.close());
    }

    void writeDialog() {
        QTemporaryDir dir;
        QTcpServer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        ProjectFiles project;
        auto &device = project.device;
        device = Device::example();
        device.transport = "tcp";
        device.port = peer.serverPort();
        device.timeout = 8000;
        const auto key = device.groups.first().points.first().key;
        const auto file = dir.filePath("Test/Test.psproj");
        QString error;
        QVERIFY2(project.create(file, error), qPrintable(error));
        mb::Memory memory(device);
        QList<mb::Frame> requests;
        QTcpSocket *socket = nullptr;
        connect(&peer, &QTcpServer::newConnection, &peer, [&] {
            socket = peer.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, buffer = QByteArray()]() mutable {
                buffer += socket->readAll();
                mb::Frame f;
                while (mb::take(buffer, false, true, f) == mb::Result::Ok) {
                    if (f.pdu.at(0) == 3) {
                        f.pdu = memory.answer(f.pdu);
                        socket->write(mb::pack(f, false));
                    } else
                        requests.append(f); // Hold writes until the test issues an explicit reply.
                }
            });
        });
        auto reply = [&](bool success) {
            auto frame = requests.last();
            frame.pdu = success ? memory.answer(frame.pdu) : QByteArray::fromHex("8603");
            socket->write(mb::pack(frame, false));
        };
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        QVERIFY(w.openProject(file));
        w.action("toggle");
        auto channel = w.findChild<Channel *>();
        auto live = w.findChild<Live *>();
        QVERIFY(channel && live);
        // An extra modal warning would hide the input and block the test event loop.
        QTimer watchdog;
        bool duplicateWarning = false;
        connect(&watchdog, &QTimer::timeout, &w, [&] {
            if (auto message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                duplicateWarning = true;
                message->reject();
            }
        });
        watchdog.start(40);
        QSignalSpy readings(channel, &Channel::samples);
        QTRY_VERIFY(!readings.isEmpty());
        live->writePoint(key);
        QPointer<QDialog> dlg = w.findChild<QDialog *>("writeDialog");
        QVERIFY(dlg && dlg->isVisible());
        auto input = dlg->findChild<QLineEdit *>("writeRawValue");
        auto mode = dlg->findChild<QComboBox *>("writeMode");
        auto send = dlg->findChild<QPushButton *>("primary");
        auto close = dlg->findChild<QCheckBox *>("closeAfterWrite");
        auto status = dlg->findChild<QLabel *>("writeStatus");
        QVERIFY(input && mode && send && close && status);
        QVERIFY(close->isChecked());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(dlg->grab().save("register-write.png"));
        input->setText("9999999");
        send->click();
        QVERIFY(dlg->isVisible() && send->isEnabled() && requests.isEmpty());
        input->setText("317");
        send->click();
        send->click();
        QTRY_COMPARE(requests.size(), 1);
        QCOMPARE(requests.last().pdu.at(0), char(6));
        QVERIFY(dlg->isVisible() && !send->isEnabled() && !mode->isEnabled());
        reply(false);
        QTRY_VERIFY(send->isEnabled());
        QVERIFY(dlg->isVisible() && status->text().contains("Modbus"));
        QCOMPARE(input->text(), "317");
        close->setChecked(false);
        mode->setCurrentIndex(1);
        send->click();
        QTRY_COMPARE(requests.size(), 2);
        QCOMPARE(requests.last().pdu.at(0), char(16));
        reply(true);
        QTRY_VERIFY(send->isEnabled());
        QVERIFY(dlg->isVisible() && status->text().contains("写入成功"));
        QCOMPARE(mode->currentIndex(), 1);
        QCOMPARE(input->selectedText(), "317");
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(dlg->grab().save("register-write-kept.png"));
        QTest::keyClicks(input, "123");
        send->click();
        QTRY_COMPARE(requests.size(), 3);
        reply(true);
        QTRY_VERIFY(send->isEnabled());
        QCOMPARE(memory.values(3, 0x3000, 1).first(), quint16(123));
        dlg->reject();
        QTRY_VERIFY(dlg.isNull());
        ProjectFiles saved;
        QVERIFY2(saved.read(file, error), qPrintable(error));
        QCOMPARE(saved.views.value("write")["closeOnSuccess"], QJsonValue(false));
        live->writePoint(key);
        dlg = w.findChild<QDialog *>("writeDialog");
        QVERIFY(dlg);
        close = dlg->findChild<QCheckBox *>("closeAfterWrite");
        QVERIFY(!close->isChecked());
        close->setChecked(true);
        input = dlg->findChild<QLineEdit *>("writeRawValue");
        send = dlg->findChild<QPushButton *>("primary");
        // A different client's in-flight write must not close this dialog.
        QVERIFY(channel->submit(0, 0, {42}, false).isEmpty());
        QTRY_COMPARE(requests.size(), 4);
        input->setText("500");
        send->click();
        QVERIFY(send->isEnabled());
        reply(true);
        QTRY_VERIFY(!channel->hasPendingWrite());
        QVERIFY(dlg && dlg->isVisible());
        send->click();
        QTRY_COMPARE(requests.size(), 5);
        QVERIFY(dlg && dlg->isVisible());
        reply(true);
        QTRY_VERIFY(dlg.isNull());
        QCOMPARE(memory.values(3, 0x3000, 1).first(), quint16(500));
        QVERIFY(!duplicateWarning);
        w.action("toggle");
        QVERIFY(w.close());
    }

    void copyPointName() {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Use the isolated offscreen clipboard");
        QTemporaryDir tmp;
        auto device = Device::example();
        const QString label = "Boost 启停请求 (0 停止，1 启动)";
        const QString longName = label + " · " + QString("扩展名称").repeated(18) + " <A&B>";
        device.groups[0].points[1].name = label;
        device.groups[0].points[2].name = longName;
        QString error;
        {
            Config config;
            QVERIFY(config.open(tmp.filePath("profiles.sqlite"), error));
            QVERIFY2(config.save(device, error), qPrintable(error));
        }
        Window w(tmp.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.resize(1340, 680);
        w.show();
        auto *view = w.findChild<QQuickWidget *>("workbench");
        auto *live = w.findChild<Live *>();
        QVERIFY(view && live);
        live->setPlotVisible(false);
        auto item = [&](const QString &key) { return visualItem(view, key); };
        QTRY_VERIFY(item("livePointName2") && item("livePointName3"));
        auto *name = item("livePointName2");
        auto *longLabel = item("livePointName3");
        QTRY_COMPARE(name->property("text").toString(), label);
        QVERIFY(longLabel->property("text").toString() != longName);
        QVERIFY(name->property("readOnly").toBool());
        const auto count = live->traceCount();
        auto pos = [](QQuickItem *control, qreal x) {
            return control->mapToScene(QPointF(x, control->height() / 2)).toPoint();
        };
        auto *clipboard = QGuiApplication::clipboard();
        const auto width = QFontMetricsF(name->property("font").value<QFont>()).horizontalAdvance("Boost");
        QTest::mousePress(view, Qt::LeftButton, {}, pos(name, 1));
        QTest::mouseMove(view, pos(name, width / 2), 20);
        QTest::mouseMove(view, pos(name, width), 20);
        QTest::mouseRelease(view, Qt::LeftButton, {}, pos(name, width));
        QTRY_COMPARE(name->property("selectedText").toString(), "Boost");
        QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(clipboard->text(), "Boost");
        QCOMPARE(live->traceCount(), count);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(80);
            QVERIFY(view->grabFramebuffer().save("point-name-selection.png"));
        }
        QTest::mouseClick(view, Qt::LeftButton, {}, pos(name, 18));
        QCOMPARE(live->traceCount(), count);

        auto *list = item("readings");
        QVERIFY(list);
        auto choose = [&](QQuickItem *cell, const QString &action) {
            // Hiding the plot resizes the viewport after the row delegates are created.
            QTRY_VERIFY(list->contains(list->mapFromScene(pos(cell, 16))));
            QTest::mouseClick(view, Qt::RightButton, {}, pos(cell, 16));
            QTRY_VERIFY(item(action) && item(action)->isVisible());
            auto *button = item(action);
            QTest::mouseClick(view, Qt::LeftButton, {}, pos(button, button->width() / 2));
        };
        choose(longLabel, "liveMenuCopyName");
        QCOMPARE(clipboard->text(), longName);
        choose(name, "liveMenuCopyName");
        QCOMPARE(clipboard->text(), label);
        choose(name, "liveMenuCopyReading");
        QVERIFY(clipboard->text().startsWith(label + "\t0x3001\t"));
        QCOMPARE(live->traceCount(), count);
    }

    void pointMenu() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QTcpServer reserve;
        QVERIFY(reserve.listen(QHostAddress::LocalHost, 0));
        Device device = Device::example();
        device.transport = "tcp";
        device.slave = true;
        device.port = reserve.serverPort();
        QString error;
        {
            Config config;
            QVERIFY(config.open(tmp.filePath("profiles.sqlite"), error));
            QVERIFY2(config.save(device, error), qPrintable(error));
        }
        Window w(tmp.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        auto view = w.findChild<QQuickWidget *>("workbench");
        auto live = w.findChild<Live *>();
        QVERIFY(view && live);
        auto item = [&](const QString &name) { return visualItem(view, name); };
        QTRY_VERIFY(item("liveReading1") && item("liveReading1")->width() > 0);
        for (bool writable : {false, true}) {
            if (writable) {
                reserve.close();
                w.action("theme");
                w.action("toggle");
            }
            QTRY_COMPARE(item("liveReading1")->property("canWrite").toBool(), writable);
            auto row = item("liveReading1");
            const auto pos = row->mapToScene(QPointF(160, row->height() / 2)).toPoint();
            QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, pos);
            QTRY_VERIFY(item("liveMenuCurve") && item("liveMenuCurve")->isVisible());
            auto curve = item("liveMenuCurve");
            auto edit = item("liveMenuEdit");
            auto write = item("liveMenuWrite");
            QVERIFY(edit && edit->isVisible());
            QCOMPARE(bool(write && write->isVisible()), writable);
            QVERIFY(curve->width() > 120 && edit->width() == curve->width());
            QCOMPARE(curve->property("text").toString(), writable ? "加入实时曲线" : "移出实时曲线");
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                auto image = view->grabFramebuffer().copy(QRect(pos - QPoint(150, 30), QSize(412, 228)));
                QVERIFY(image.save(writable ? "live-menu-light.png" : "live-menu-dark.png"));
            }
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                              curve->mapToScene(curve->boundingRect().center()).toPoint());
            QTRY_COMPARE(live->traceCount(), writable ? 1 : 0);
        }
        // The local slave emits its acknowledgement from inside submit().
        live->writePoint(device.groups.first().points.first().key);
        QPointer<QDialog> dlg = w.findChild<QDialog *>("writeDialog");
        QVERIFY(dlg && dlg->isVisible());
        QVERIFY(!dlg->findChild<QComboBox *>("writeMode")->isVisible());
        auto close = dlg->findChild<QCheckBox *>("closeAfterWrite");
        auto input = dlg->findChild<QLineEdit *>("writeRawValue");
        auto send = dlg->findChild<QPushButton *>("primary");
        close->setChecked(false);
        input->setText("42");
        send->click();
        QVERIFY(dlg->isVisible() && send->isEnabled());
        QCOMPARE(input->selectedText(), "42");
        close->setChecked(true);
        input->setText("43");
        send->click();
        QTRY_VERIFY(dlg.isNull());
        w.action("toggle");
    }

    void modbusStatusAndProjectRail() {
        QTemporaryDir tmp;
        QTcpServer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto device = Device::example();
        device.name = "主站通信测试";
        device.transport = "tcp";
        device.port = peer.serverPort();
        device.interval = 35;
        device.timeout = 140;
        device.connectRetry = 100;
        device.autoResetFailThreshold = 3;
        device.autoResetCooldown = 1;
        device.groups[0].points[0].alarms << Rule{">=", "频率提示", 1};
        bool high = false;
        mb::Memory memory(device);
        int opened = 0;
        bool reply = true;
        connect(&peer, &QTcpServer::newConnection, &peer, [&] {
            auto *s = peer.nextPendingConnection();
            ++opened;
            connect(s, &QTcpSocket::readyRead, s, [&, s, buffer = QByteArray()]() mutable {
                buffer += s->readAll();
                mb::Frame frame;
                while (mb::take(buffer, false, true, frame) == mb::Result::Ok)
                    if (reply) {
                        frame.pdu = memory.answer(frame.pdu);
                        if (high && frame.pdu.size() >= 4)
                            frame.pdu[3] = 10;
                        s->write(mb::pack(frame, false));
                    }
            });
        });
        QString error;
        {
            Config config;
            QVERIFY(config.open(tmp.filePath("profiles.sqlite"), error));
            QVERIFY2(config.save(device, error), qPrintable(error));
        }
        Window w(tmp.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.resize(940, 620);
        w.show();
        auto *view = w.findChild<QQuickWidget *>("projectRail");
        QVERIFY(view);
        const auto id = QString::number(w.deviceId());
        auto header = [&] { return visualItem(view, "projectHeader" + id); };
        QTRY_VERIFY(header());
        QPointer<QQuickItem> row = header();
        QPointer<QQuickItem> dot = visualItem(view, "projectIndicator" + id);
        QVERIFY(dot);
        QSignalSpy resets(&w, &Window::devicesChanged);
        const auto buttons = w.statusBar()->findChildren<QToolButton *>("footerItem");
        auto part = [&](const QString &text) -> QToolButton * {
            for (auto *button : buttons)
                if (button->isVisible() && button->text().contains(text))
                    return button;
            return nullptr;
        };
        w.action("toggle");
        QTRY_VERIFY(part("通信正常"));
        auto *communication = part("通信正常");
        QVERIFY(communication->toolTip().contains("TCP 已连接"));
        QVERIFY(!part("TCP 已连接"));
        const auto slot = communication->geometry();
        QVERIFY(!w.hasFailure());
        QVERIFY(dot);
        const auto green = dot->property("color");
        reply = false;
        QTRY_VERIFY(w.hasFailure() && part("Modbus 无响应") == communication);
        auto *workbench = w.findChild<QQuickWidget *>("workbench");
        QVERIFY(workbench);
        auto *group = visualItem(workbench, "liveHeader0");
        auto *time = visualItem(workbench, "groupSampleTime0");
        QVERIFY(group && time && !group->property("fresh").toBool());
        QVERIFY(time->property("text").toString().startsWith("上次采样"));
        QCOMPARE(communication->geometry(), slot);
        QVERIFY(communication->toolTip().contains("运行状态 · 从站 1 / FC3 · 等待响应超时"));
        QVERIFY(dot && dot->property("color") != green);
        QSignalSpy flashes(dot, SIGNAL(colorChanged()));
        QVERIFY(flashes.isValid());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(w.grab().save("health-timeout.png"));
        // The port reopens twice. Neither a new connection nor a timeout may
        // turn the row green, replace the delegate or clear the Modbus error.
        bool sawReopen = false, flickered = false;
        const auto observer = connect(&w, &Window::stateChanged, &w, [&] {
            sawReopen |= communication->toolTip().contains("TCP 重连中");
            flickered |= part("Modbus 无响应") != communication;
        });
        QTRY_VERIFY(opened >= 3 && communication->toolTip().contains("TCP 已连接"));
        disconnect(observer);
        QVERIFY(sawReopen && !flickered);
        QVERIFY(w.hasFailure() && part("Modbus 无响应"));
        QVERIFY(resets.isEmpty() && flashes.isEmpty());
        QVERIFY(row && row == header() && dot);
        for (auto *button : buttons)
            if (button->isVisible())
                QVERIFY(w.statusBar()->rect().contains(button->geometry()));
        reply = true;
        QTRY_VERIFY(!w.hasFailure() && part("通信正常") == communication);
        QCOMPARE(dot->property("color"), green);
        QVERIFY(group->property("fresh").toBool());
        QVERIFY(time->property("text").toString().startsWith("更新"));
        QCOMPARE(flashes.count(), 1);
        w.action("toggle");
        QTRY_VERIFY(part("已停止") == communication);
        QVERIFY(resets.isEmpty() && row && row == header());

        // Watch a different project throughout a full failure and recovery.
        const int background = w.deviceId();
        w.action("toggle");
        QTRY_VERIFY(part("通信正常"));
        w.action("demo");
        const int foreground = w.deviceId();
        QVERIFY(foreground != background && w.running());
        QTRY_VERIFY(header() && visualItem(view, "projectStatus" + id));
        QPointer<QQuickItem> label = visualItem(view, "projectStatus" + id);
        QPointer<QQuickItem> badge = visualItem(view, "projectAlarms" + id);
        QPointer<QQuickItem> indicator = visualItem(view, "projectIndicator" + id);
        auto statusIs = [&](const QString &s) {
            return label && label->isVisible() && label->property("text").toString() == s;
        };
        QTRY_VERIFY(statusIs("通信正常") && indicator && indicator->property("color") == green);
        QVERIFY(badge && !badge->isVisible());
        QSignalSpy selections(&w, &Window::selectionChanged);
        resets.clear();
        const auto foregroundText = communication->text();
        high = true;
        QTRY_VERIFY(badge && badge->isVisible());
        high = false;
        QTRY_VERIFY(badge && !badge->isVisible());
        high = true;
        QTRY_VERIFY(badge && badge->isVisible());
        reply = false;
        const int previous = opened;
        QTRY_VERIFY(statusIs("Modbus 无响应") && opened > previous);
        QVERIFY(indicator && indicator->property("color") != green);
        QVERIFY(badge && !badge->isVisible());
        QVERIFY(!w.hasFailure());
        QCOMPARE(communication->text(), foregroundText);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(w.grab().save("background-error.png"));
        reply = true;
        QTRY_VERIFY(statusIs("通信正常") && badge && badge->isVisible());
        QVERIFY(indicator && indicator->property("color") == green);
        w.setProjectRunning(background, false);
        QTRY_VERIFY(statusIs("已停止") && badge && !badge->isVisible());
        QVERIFY(resets.isEmpty() && selections.isEmpty());
        QCOMPARE(w.deviceId(), foreground);
        QCOMPARE(communication->text(), foregroundText);
    }

    void groupFailureMenu() {
        QTemporaryDir tmp;
        QTcpServer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = Device::example();
        d.transport = "tcp";
        d.port = peer.serverPort();
        d.timeout = 115;
        d.interval = 50;
        d.autoResetFailThreshold = 0;
        d.groups.clear();
        for (int unit = 1; unit <= 11; ++unit) {
            Group group;
            group.name = QString("分组 %1").arg(unit);
            group.unit = unit;
            group.start = 0x1000 + unit * 0x10;
            group.count = unit == 11 ? 1 : 4;
            Point point;
            point.name = "转速";
            point.address = group.start;
            group.points << point;
            d.groups << group;
        }
        d.groups[5].name = "06 运行监控 · 目标转速、斜率与功率";
        d.groups[6].name = "07 运行监控 · 电流环与 PI";
        d.groups[10].name = "11 Boost 设置";
        mb::Memory memory(d);
        QSet<int> failing{6, 7, 11};
        connect(&peer, &QTcpServer::newConnection, &peer, [&] {
            auto *s = peer.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [&, s, buffer = QByteArray()]() mutable {
                buffer += s->readAll();
                mb::Frame f;
                while (mb::take(buffer, false, true, f) == mb::Result::Ok) {
                    if (f.unit == 6 && failing.contains(f.unit))
                        continue;
                    f.pdu = failing.contains(f.unit) ? QByteArray::fromHex("8302") : memory.answer(f.pdu);
                    s->write(mb::pack(f, false));
                }
            });
        });
        QString error;
        {
            Config config;
            QVERIFY(config.open(tmp.filePath("profiles.sqlite"), error));
            QVERIFY2(config.save(d, error), qPrintable(error));
        }
        Window w(tmp.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.resize(1160, 670);
        w.show();
        w.action("toggle");
        auto *menu = w.findChild<QMenu *>("deviceCommands");
        QVERIFY(menu);
        const auto parts = w.statusBar()->findChildren<QToolButton *>("footerItem");
        auto button = [&](const QString &text) -> QToolButton * {
            for (auto *part : parts)
                if (part->isVisible() && part->text().contains(text))
                    return part;
            return nullptr;
        };
        auto labels = [&](const QString &role) {
            QStringList result;
            for (auto *label : menu->findChildren<QLabel *>(role))
                result << label->text();
            return result;
        };
        QTRY_VERIFY(button("3/11 组异常"));
        QTest::mouseClick(button("3/11 组异常"), Qt::LeftButton);
        QTRY_VERIFY(menu->isVisible());
        QCOMPARE(labels("transportName"), QStringList{"TCP"});
        QCOMPARE(labels("transportValue"), QStringList{"已连接"});
        QCOMPARE(labels("protocolValue"), QStringList{"异常 3/11 组"});
        QSignalSpy closed(menu, &QMenu::aboutToHide);
        const auto names = labels("failureName");
        QCOMPARE(names, QStringList({d.groups[5].name, d.groups[6].name, d.groups[10].name}));
        QCOMPARE(labels("failureReason"), QStringList({"等待响应超时", "Modbus 异常码 2", "Modbus 异常码 2"}));
        QVERIFY(labels("secondary").join("\n").contains("从站 6   ·   FC03   ·   0x1060 – 0x1063"));
        QVERIFY(labels("secondary").join("\n").contains("从站 11   ·   FC03   ·   0x10B0"));
        auto *list = menu->findChild<QScrollArea *>("modbusFailures");
        QVERIFY(list && list->isVisible());
        auto *settings = menu->actions().at(menu->actions().size() - 2);
        auto *diagnostics = menu->actions().last();
        QCOMPARE(settings->text(), "通信设置…");
        QCOMPARE(diagnostics->text(), "通信诊断");
        QTRY_VERIFY(menu->rect().contains(menu->actionGeometry(diagnostics)));
        QVERIFY(!list->verticalScrollBar()->isVisible());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(menu->grab().save("failure-menu.png"));

        // Membership can change without changing the total number of failures.
        failing = {2, 7, 11};
        QTRY_COMPARE(labels("failureName"), QStringList({d.groups[1].name, d.groups[6].name, d.groups[10].name}));
        for (int i = 1; i <= 11; ++i)
            failing.insert(i);
        QTRY_COMPARE(labels("failureName").size(), 11);
        QTRY_VERIFY(list->verticalScrollBar()->isVisible());
        QVERIFY(menu->rect().contains(menu->actionGeometry(diagnostics)));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(menu->grab().save("failure-many.png"));

        failing = {11};
        QTRY_COMPARE(labels("failureName"), QStringList({d.groups.last().name}));
        QTRY_VERIFY(!list->verticalScrollBar()->isVisible());
        QVERIFY(menu->rect().contains(menu->actionGeometry(diagnostics)));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(menu->grab().save("failure-one.png"));

        failing.clear();
        QTRY_VERIFY(button("通信正常") && labels("failureName").isEmpty());
        QCOMPARE(labels("protocolValue"), QStringList{"正常"});
        QCOMPARE(menu->actions().last(2), QList<QAction *>({settings, diagnostics}));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(menu->grab().save("healthy-menu.png"));
        QVERIFY(menu->isVisible() && closed.isEmpty());
        failing = {7};
        QTRY_COMPARE(labels("failureName"), QStringList({d.groups[6].name}));
        QVERIFY(menu->rect().contains(menu->actionGeometry(diagnostics)));
        QVERIFY(menu->isVisible() && closed.isEmpty());
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!menu->isVisible());
        QTRY_VERIFY(button("1/11 组异常"));
        QTest::mouseClick(button("1/11 组异常"), Qt::LeftButton);
        QTRY_VERIFY(menu->isVisible());
        QCOMPARE(labels("failureName"), QStringList({d.groups[6].name}));
        QTest::keyClick(menu, Qt::Key_Escape);
    }

    void projectControls() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QString error;
        Window w(tmp.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        auto view = w.findChild<QQuickWidget *>("projectRail");
        auto live = w.findChild<Live *>();
        QVERIFY(view && live);
        w.action("demo");
        const int first = w.deviceId();
        live->setPlotVisible(false);
        w.action("demo");
        const int second = w.deviceId();
        QVERIFY(first != second && w.running() && live->plotVisible());
        auto button = [&](int id) { return visualItem(view, "projectToggle" + QString::number(id)); };
        auto click = [&](int id, QString before, QString after) {
            QTRY_VERIFY(button(id) && button(id)->isVisible() && button(id)->width() > 30);
            auto icon = [&](const QString &action) {
                return visualItem(view, (action == "启动" ? "projectPlay" : "projectPause") + QString::number(id));
            };
            QCOMPARE(button(id)->property("text").toString(), before);
            QTRY_VERIFY(icon(before) && icon(before)->isVisible() && icon(before)->width() >= 14);
            auto pos = button(id)->mapToScene(button(id)->boundingRect().center()).toPoint();
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, pos);
            QTRY_VERIFY(button(id) && button(id)->property("text").toString() == after);
            QTRY_VERIFY(icon(after) && icon(after)->isVisible() && !icon(before));
            QCOMPARE(w.deviceId(), second);
            QVERIFY(w.running());
        };
        QTRY_VERIFY(button(first) && button(second));
        click(first, "停止", "启动");
        w.setProjectRunning(first, false);
        w.setSideWidth(175);
        QTest::qWait(80);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(w.grab().save("project-narrow.png"));
        click(first, "启动", "停止");
        w.setSideWidth(228);
        QTest::qWait(80);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(w.grab().save("project-multi.png"));
        QVERIFY(w.choose(first));
        QVERIFY(w.running() && !live->plotVisible());
        QVERIFY(w.choose(second));
        QVERIFY(w.running() && live->plotVisible());
        w.setProjectRunning(first, false);
        w.setProjectRunning(second, false);
        QVERIFY(!w.running());
    }

    void selectedPointFilter() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.resize(1100, 650);
        w.show();
        w.action("demo");
        auto live = w.findChild<Live *>();
        auto view = w.findChild<QQuickWidget *>("workbench");
        auto menu = w.findChild<QAction *>("toggleOnlySelected");
        QVERIFY(live && view && menu);
        live->setPlotVisible(false);
        auto item = [&](QString name) { return visualItem(view, name); };
        QTRY_VERIFY(item("readings") && item("readings")->height() > 180);
        auto click = [&](QString name) {
            QTRY_VERIFY(item(name) && item(name)->isVisible() && item(name)->width() > 0);
            QVERIFY(!view->grabFramebuffer().isNull());
            auto control = item(name);
            QVERIFY(control);
            auto pos = control->mapToScene(control->boundingRect().center()).toPoint();
            QVERIFY(view->rect().contains(pos));
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, pos);
        };
        auto snapshot = [&](QString name) {
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                QTest::qWait(100);
                QVERIFY(view->grabFramebuffer().save(name + ".png"));
            }
        };
        QCOMPARE(live->rowCount(), 5);
        QVERIFY(!menu->isChecked() && !live->onlySelected());
        snapshot("live-unfiltered");
        QCOMPARE(live->traceCount(), 1);
        click("liveReading3");
        QCOMPARE(live->traceCount(), 1);
        auto *box = item("liveCurveCheck3");
        QVERIFY(box);
        const auto outside = box->mapToScene(QPointF(box->width() + 2, box->height() / 2)).toPoint();
        QTest::mouseClick(view, Qt::LeftButton, {}, outside);
        QCOMPARE(live->traceCount(), 1);
        click("liveCurveCheck3");
        QCOMPARE(live->traceCount(), 2);
        click("livePointName3");
        QCOMPARE(live->traceCount(), 2);
        click("liveReading3");
        QCOMPARE(live->traceCount(), 2);
        click("onlySelected");
        QVERIFY(live->onlySelected() && menu->isChecked());
        QCOMPARE(live->rowCount(), 3);
        QVERIFY(live->index(0).data(live->roleNames().key("groupDetail")).toString().contains("2/4"));
        snapshot("live-selected");
        live->setFilterText("0x3001");
        QCOMPARE(live->rowCount(), 0);
        live->setFilterText("0x3002");
        QCOMPARE(live->rowCount(), 2);
        QCOMPARE(live->index(1).data(live->roleNames().key("rowName")).toString(), "母线电压");
        live->setFilterText({});
        QCOMPARE(live->traceCount(), 2);
        w.resize(800, 575);
        snapshot("live-selected-narrow");
        QTRY_VERIFY(item("liveReading1") && item("liveReading1")->property("plotted").toBool());
        click("liveCurveCheck1");
        QTRY_COMPARE(live->rowCount(), 2);
        QCOMPARE(live->traceCount(), 1);
        QCOMPARE(live->index(1).data(live->roleNames().key("curveIndex")).toInt(), 0);
        live->clearCurves();
        QCOMPARE(live->rowCount(), 0);
        QVERIFY(live->onlySelected());
        snapshot("live-selected-empty");
        menu->trigger();
        QVERIFY(!live->onlySelected() && !item("onlySelected")->property("checked").toBool());
        QCOMPARE(live->rowCount(), 5);
        QCOMPARE(live->traceCount(), 0);
        w.action("toggle");
        QVERIFY(w.close());
    }

    void observation() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QString error;
        Device device = Device::example();
        device.interval = 120;
        device.groups[0].points[0].alarms << Rule{">=", "频率提示", 1};
        Group second;
        second.name = "附加分组";
        second.start = 200;
        Point extra;
        extra.address = 200;
        extra.name = "备用值";
        second.points << extra;
        device.groups << second;
        {
            Config config;
            QVERIFY(config.open(tmp.filePath("profiles.sqlite"), error));
            QVERIFY2(config.save(device, error), qPrintable(error));
        }
        Window w(tmp.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        auto live = w.findChild<Live *>();
        QVERIFY(live);
        const auto roles = live->roleNames();
        auto get = [&](int row, const QByteArray &role) { return live->index(row).data(roles.key(role)); };
        QCOMPARE(live->rowCount(), 7);
        QCOMPARE(live->traceCount(), 1);
        QVERIFY(get(0, "kindHeader").toBool());
        QCOMPARE(get(1, "rawText").toString(), "—");
        QCOMPARE(get(1, "curveIndex").toInt(), 0);
        auto view = w.findChild<QQuickWidget *>("workbench");
        QVERIFY(view && view->rootObject());
        auto item = [&](const QString &name) { return visualItem(view, name); };
        QTRY_VERIFY_WITH_TIMEOUT(item("readings"), 4000);
        auto click = [&](const QString &name) {
            auto button = item(name);
            if (!button || !button->isVisible())
                return false;
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                              button->mapToScene(button->boundingRect().center()).toPoint());
            return true;
        };
        QVERIFY(click("foldAll"));
        QTRY_COMPARE(live->rowCount(), 2);
        QVERIFY(live->allFolded());
        QVERIFY(click("foldAll"));
        QTRY_COMPARE(live->rowCount(), 7);
        QPersistentModelIndex nextGroup(live->index(5));
        live->fold(0);
        QCOMPARE(live->rowCount(), 3);
        QCOMPARE(nextGroup.row(), 1);
        live->fold(0);
        QCOMPARE(nextGroup.row(), 5);
        QCOMPARE(get(6, "rowName").toString(), "备用值");
        live->setFilterText("0x3001");
        QCOMPARE(live->rowCount(), 2);
        QCOMPARE(get(1, "rowName").toString(), "电机转速");
        live->setFilterText("12290");
        QCOMPARE(get(1, "rowName").toString(), "母线电压");
        live->setFilterText("附加分组");
        QCOMPARE(get(1, "rowName").toString(), "备用值");
        live->setFilterText({});
        w.action("toggle");
        QTRY_COMPARE(live->alarmCount(), 1);
        QVERIFY(live->alarmText().contains("频率提示"));
        QCOMPARE(get(0, "warningCount").toInt(), 1);
        QVERIFY(get(1, "fresh").toBool());
        QVERIFY(!get(1, "canWrite").toBool());
        QVERIFY(get(1, "displayText").toString().endsWith(" Hz"));
        QCOMPARE(get(4, "displayText").toString(), "运行");
        QCOMPARE(get(4, "rawText").toString(), "1");
        QTRY_VERIFY_WITH_TIMEOUT(get(1, "flash").toBool(), 3000);
        live->toggleCurve(extra.key);
        QVERIFY(click("onlySelected"));
        QCOMPARE(live->rowCount(), 4);
        QCOMPARE(get(3, "rowName").toString(), "备用值");
        QVERIFY(click("onlyAlarms"));
        QCOMPARE(live->rowCount(), 2);
        QCOMPARE(get(1, "rowName").toString(), "实际频率");
        live->toggleCurve(device.groups[0].points[0].key);
        QCOMPARE(live->rowCount(), 0);
        QCOMPARE(live->alarmCount(), 1);
        live->showAlarms();
        QVERIFY(!live->onlySelected());
        QCOMPARE(live->rowCount(), 2);
        live->toggleCurve(extra.key);
        live->toggleCurve(device.groups[0].points[0].key);
        live->pauseGroup(0, true);
        QCOMPARE(live->alarmCount(), 0);
        QCOMPARE(live->rowCount(), 0);
        live->setOnlyAlarms(false);
        QVERIFY(get(0, "paused").toBool());
        QVERIFY(!get(1, "flash").toBool());
        live->pauseGroup(0, false);
        QTRY_COMPARE(live->alarmCount(), 1);
        for (int i = 1; i < 4; ++i)
            live->toggleCurve(device.groups[0].points[i].key);
        QCOMPARE(live->traceCount(), 4);
        live->toggleCurve(extra.key);
        QCOMPARE(live->traceCount(), 5);
        QCOMPARE(get(6, "curveIndex").toInt(), 4);
        QCOMPARE(w.findChild<QLabel *>("curveCount")->text(), "5 条");
        QVERIFY(live->traceColor(4) != live->traceColor(0));
        live->selectDevice();
        QCOMPARE(live->traceCount(), 5);
        QCOMPARE(get(6, "curveIndex").toInt(), 4);
        live->toggleCurve(device.groups[0].points[1].key);
        QCOMPARE(live->traceCount(), 4);
        QCOMPARE(get(6, "curveIndex").toInt(), 3);
        live->clearCurves();
        QCOMPARE(live->traceCount(), 0);
        live->toggleCurve(extra.key);
        live->setUseRaw(true);
        live->selectDevice();
        QVERIFY(live->useRaw());
        QCOMPARE(live->traceCount(), 1);
        QCOMPARE(get(6, "curveIndex").toInt(), 0);
        w.action("toggle");
        QTRY_COMPARE(live->alarmCount(), 0);
        QVERIFY(!get(1, "fresh").toBool());
        QVERIFY(w.close());
    }
};
QTEST_MAIN(LiveTests)
#include "live_tests.moc"
