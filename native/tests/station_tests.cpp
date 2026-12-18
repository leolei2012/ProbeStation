#include "window.h"
#include "runtime_log.h"
#include "archive.h"
#include "board.h"
#include "panels.h"
#include "projects.h"
#include "live.h"
#include "plot.h"
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include "assistant.h"
#include "firmware.h"
#include "gateway.h"
#include "sheets.h"
#include <QWebSocket>
#include <QtNetwork>
#include <QtTest>
#include <QtConcurrent>
#include <QtWidgets>
#include <QtSql>

using namespace ps;
class StationTests : public QObject {
    Q_OBJECT
  signals:
    void directoryRequested(const QUrl &url);

  private slots:
    void codec() {
        auto d = Device::example();
        auto g = d.groups[0];
        auto p = g.points[0];
        for (auto type : types()) {
            p.type = type;
            QString input = type.startsWith("bin")   ? "1011"
                            : type.startsWith("hex") ? "0xABCD"
                            : type.startsWith("q")   ? "-0.5"
                                                     : "42";
            auto words = encode(type, input);
            QVERIFY2(words.has_value(), qPrintable(type));
            QCOMPARE(words->size(), width(type));
            auto r = decode(d, g, p, *words, 1);
            QVERIFY(r.valid);
            QCOMPARE(r.number, type.startsWith("bin")   ? 11.
                               : type.startsWith("hex") ? 43981.
                               : type.startsWith("q")   ? -.5
                                                        : 42.);
        }
        QCOMPARE(encode("hex16-LE", "0xABCD").value().first(), 0xcdab);
        QCOMPARE(encode("uint32-LE", "65538").value(), Words({2, 1}));
        QVERIFY(!encode("uint16", "-1"));
        QVERIFY(!encode("int16", "32768"));
        QVERIFY(!encode("hex16", "10000"));
        p.type = "uint16";
        p.alarms = {{">=", "超限", 583}};
        auto r = decode(d, g, p, {583}, 100);
        QCOMPARE(r.raw, "583");
        QCOMPARE(r.display, "58.3 Hz");
        QCOMPARE(r.alarm, "超限");
        QCOMPARE(decode(d, g, g.points[3], {1}, 100).display, "运行");
    }
    void configuration() {
        QTemporaryDir temp;
        QString error;
        Config config;
        QVERIFY(config.open(temp.filePath("profiles.sqlite"), error));
        auto d = Device::example();
        QVERIFY(config.save(d, error));
        QVERIFY(d.id > 0);
        QCOMPARE(config.devices(error)[0].json(), d.json());
        auto bad = d;
        bad.groups[0].points[0].address = 90000;
        QList<Device> imported{d, bad};
        QVERIFY(!config.importDevices(imported, error));
        error.clear();
        QCOMPARE(config.devices(error).size(), 1);
        QList<Device> copy{Device::parse(d.json())};
        QVERIFY(config.importDevices(copy, error));
        QVERIFY(copy.first().id != d.id);
        auto path = temp.filePath("copy.sqlite");
        QVERIFY(config.backup(path, error));
        Config backup;
        QVERIFY(backup.open(path, error));
        QCOMPARE(backup.devices(error).size(), 2);
    }
    void sheets() {
        QTemporaryDir dir;
        auto example = Device::example();
        auto &p = example.groups[0].points[0];
        p.alarms << Rule{">=", "警告", 500};
        p.quantity = 8;
        auto path = dir.filePath("test.xlsx");
        exportPoints(example, path);
        auto groups = importPoints(path);
        QCOMPARE(groups.first().points[0].alarms.first().message, "警告");
        QCOMPARE(groups.first().points[0].quantity, 8);
        QCOMPARE(groups.first().points[3].labels, example.groups[0].points[3].labels);
        QFile mbp(dir.filePath("test.mbp"));
        QVERIFY(mbp.open(QIODevice::WriteOnly));
        mbp.write("[Window1]\nFunction=03\nAddress=40003\nQuantity=2\nAlias=Speed\n");
        mbp.close();
        QCOMPARE(importMbp(mbp.fileName()).first().start, 2);
    }
    void upgrade() {
        QCOMPARE(iap::checksum("123456789"), quint32(0xcbf43926));
        QByteArray bin(300, 'A'), sent;
        int percent = 0, next = 0;
        std::atomic_bool cancel = false;
        iap::transfer(
            bin, 128,
            [&](QByteArray p, int) {
                if (p[1] == 2) {
                    if (next++ == 0)
                        return QByteArray::fromHex("410201");
                    sent += p.mid(4);
                }
                if (p[1] == 4)
                    return QByteArray::fromHex("4104000000");
                return p.first(2) + char(0);
            },
            cancel, [&](int n) { percent = n; });
        QCOMPARE(percent, 100);
        QCOMPARE(sent, bin);
        auto bad = [](QByteArray, int) { return QByteArray::fromHex("410300"); };
        QVERIFY_EXCEPTION_THROWN(iap::transfer(bin, 128, bad, cancel, [](int) {}), std::runtime_error);
        cancel = true;
        QVERIFY_EXCEPTION_THROWN(iap::transfer(bin, 128, bad, cancel, [](int) {}), std::runtime_error);
    }
    void iapLoopback() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        auto d = Device::example();
        d.transport = "tcp";
        d.port = server.serverPort();
        QByteArray image(293, 'Z'), received;
        int end = 0;
        std::atomic_bool cancel = false;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            auto sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::readyRead, &server, [&, sock] {
                auto bytes = sock->property("frame").toByteArray() + sock->readAll();
                mb::Frame f;
                auto result = mb::take(bytes, false, true, f);
                sock->setProperty("frame", bytes);
                if (result != mb::Result::Ok)
                    return;
                if (f.pdu[1] == 2)
                    received += f.pdu.mid(4);
                if (f.pdu[1] == 3)
                    end++;
                f.pdu = f.pdu.first(2) + char(0);
                sock->write(mb::pack(f, false));
            });
        });
        auto future = QtConcurrent::run([&]() -> QString {
            try {
                iap::flash(d, 1, image, 128, cancel, [](int) {});
                return {};
            } catch (const std::exception &e) {
                return QString::fromUtf8(e.what());
            }
        });
        QTRY_VERIFY_WITH_TIMEOUT(future.isFinished(), 15000);
        auto error = future.result();
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(end, 1);
        QCOMPARE(received, image);
    }
    void frames() {
        using namespace mb;
        QCOMPARE(pack({1, 1, read(3, 0, 10)}, true).toHex(), "01030000000ac5cd");
        for (bool rtu : {true, false}) {
            auto message = pack({99, 1, read(3, 1, 2)}, rtu);
            Frame f;
            auto buffer = message.left(3);
            QCOMPARE(take(buffer, rtu, true, f), Result::Partial);
            buffer += message.mid(3) + message;
            QCOMPARE(take(buffer, rtu, true, f), Result::Ok);
            QCOMPARE(buffer, message);
            QCOMPARE(f.unit, 1);
            QCOMPARE(f.pdu, read(3, 1, 2));
            if (!rtu)
                QCOMPARE(f.tx, 99);
            if (rtu) {
                buffer[5] ^= char(1);
                QCOMPARE(take(buffer, true, true, f), Result::Bad);
            }
        }
        Device d;
        for (int fc = 1; fc <= 4; fc++) {
            Group g;
            g.fc = fc;
            g.count = 12;
            d.groups << g;
        }
        Memory mem(d);
        for (int fc : {1, 3})
            for (auto values : {Words{1}, Words{0, 1, 1}}) {
                auto req = write(fc, 0, values, values.size() > 1);
                Words received;
                QVERIFY(check(req, mem.answer(req), received).isEmpty());
                req = read(fc, 0, values.size());
                QVERIFY(check(req, mem.answer(req), received).isEmpty());
                QCOMPARE(received, values);
            }
        QCOMPARE(mem.answer(read(3, 11, 2)).toHex(), "8302");
        QVERIFY(write(4, 0, {1}, false).isEmpty());
        auto bad = write(3, 0, {1, 2}, true);
        bad.chop(1);
        QCOMPARE(mem.answer(bad).toHex(), "9003");
    }
    void loopback() {
        QTcpServer reserve;
        QVERIFY(reserve.listen(QHostAddress::LocalHost, 0));
        Device device = Device::example();
        device.transport = "tcp";
        device.slave = true;
        device.port = reserve.serverPort();
        reserve.close();
        device.interval = 30;
        Channel slave(device);
        slave.start();
        QVERIFY(slave.running());
        device.slave = false;
        device.id = 2;
        Channel master(device);
        QSignalSpy incoming(&master, &Channel::samples), written(&master, &Channel::written);
        master.start();
        QTRY_VERIFY_WITH_TIMEOUT(incoming.count() > 0, 4000);
        QVERIFY(master.submit(0, 0, {583}, false).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(written.count(), 1, 3000);
        QVERIFY(written[0][1].toBool());
        QTRY_COMPARE_WITH_TIMEOUT(incoming.last()[0].value<Batch>().first().raw, "583", 3000);
        QVERIFY(master.submit(0, 1, {1600}, true).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(written.count(), 2, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(incoming.last()[0].value<Batch>().at(1).raw, "1600", 3000);
        master.stop();
        slave.stop();
    }
    void history() {
        QTemporaryDir dir;
        auto path = dir.filePath("test.duckdb");
        auto d = Device::example();
        d.id = 1;
        auto group = d.groups[0];
        auto p = group.points[0];
        p.name = "压缩机 ' 频率";
        {
            History h;
            h.open(path);
            Batch batch;
            for (int i = 0; i < 5000; ++i)
                batch << decode(d, group, p, {quint16(i == 4567 ? 65535 : i)}, 10000 + i);
            h.append(batch);
            Range r{1, 10000, 15000};
            auto coverage = h.stats(r);
            QCOMPARE(coverage.count, 5000);
            auto fields = h.signalsFor(r);
            QCOMPARE(fields.size(), 1);
            QCOMPARE(fields[0].first, p.key);
            auto trace = h.trace(r, p.key);
            QVERIFY(trace.points.size() < 5000);
            QVERIFY(std::any_of(trace.points.begin(), trace.points.end(),
                                [](QPointF p) { return p.y() > 6553; }));
            QCOMPARE(h.rows(r).size(), 1000);
            QCOMPARE(h.rows(r)[0].raw, "4999");
            auto xlsx = dir.filePath("data.xlsx");
            historyBook(h, r, xlsx);
            QVERIFY(QFileInfo(xlsx).size() > 1000);
            QString csv = dir.filePath("中文.csv");
            h.exportCsv(r, csv);
            QFile f(csv);
            QVERIFY(f.open(QIODevice::ReadOnly));
            auto text = f.readAll();
            QCOMPARE(text.count('\n'), 5001);
            QVERIFY(text.contains(clockText(10000, true).toUtf8()));
            QVERIFY(text.contains("local_time,device"));
            QVERIFY(text.contains("timestamp_ms"));
            h.save({"", "低频启动", "首轮测试", {1, 10000, 10010}, true});
            QVERIFY_EXCEPTION_THROWN(h.clean(r, coverage), std::runtime_error);
            QCOMPARE(h.stats(r).protectedRows, 10);
            QCOMPARE(h.clean(r, h.stats(r)), 4990);
            h.checkpoint();
            auto snapshot = dir.filePath("backup.duckdb");
            h.backup(snapshot);
            History backup;
            backup.open(snapshot);
            QCOMPARE(backup.stats(r).count, 10);
            QCOMPARE(backup.experiments().size(), 1);
        }
        History reopened;
        reopened.open(path);
        QCOMPARE(reopened.stats({1, 10000, 15000}).count, 10);
        auto e = reopened.experiments().first();
        QVERIFY(e.locked);
        QVERIFY_EXCEPTION_THROWN(reopened.forget(e.id), std::runtime_error);
        e.locked = false;
        reopened.save(e);
        reopened.forget(e.id);
        QCOMPARE(reopened.stats(e.range).count, 10);
    }
    void interruptedWrite() {
        QTcpServer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = Device::example();
        d.transport = "tcp";
        d.port = peer.serverPort();
        d.timeout = 5000;
        Channel master(d);
        QSignalSpy ack(&master, &Channel::written);
        master.start();
        QTRY_VERIFY(peer.hasPendingConnections());
        auto socket = peer.nextPendingConnection();
        QTRY_VERIFY(socket->bytesAvailable() >= 12);
        auto incoming = socket->readAll();
        mb::Frame f;
        QCOMPARE(mb::take(incoming, false, true, f), mb::Result::Ok);
        QVERIFY(master.submit(0, 0, {321}, false).isEmpty());
        f.pdu = mb::Memory(d).answer(f.pdu);
        socket->write(mb::pack(f, false));
        QTRY_VERIFY(socket->bytesAvailable() >= 12);
        master.stop();
        QCOMPARE(ack.size(), 1);
        QVERIFY(!ack.first()[1].toBool());
        QVERIFY(ack.first()[0].toString().contains("结果未知"));
        master.stop();
        QCOMPARE(ack.size(), 1);
    }
    void services() {
        QTemporaryDir dir;
        RuntimeLog runtime(dir.path());
        RuntimeLog::event("project.menu", 7);
        Window w(dir.path());
        QString err;
        QVERIFY(w.initialize(err));
        Operations op(&w);
        Gateway server(nullptr, [&](QString n, QJsonObject p, Reply r) { op.call(n, p, r); });
        QVERIFY2(server.start(false, 0, 0, false, err), qPrintable(err));
        auto base = [&](bool mcp) { return "http://127.0.0.1:" + QString::number(server.port(mcp)); };
        QNetworkAccessManager net;
        auto http = [&](QString path, QJsonObject data, bool browser = false) {
            QNetworkRequest req{QUrl(base(path == "/mcp") + path)};
            if (browser)
                req.setRawHeader("Origin", "https://example.invalid");
            req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            auto r = data.isEmpty() ? net.get(req) : net.post(req, QJsonDocument(data).toJson());
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            QTimer::singleShot(3000, &loop, &QEventLoop::quit);
            loop.exec();
            auto result = qMakePair(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
                                    QJsonDocument::fromJson(r->readAll()));
            r->deleteLater();
            return result;
        };
        QCOMPARE(http("/api/devices", {}, true).first, 403);
        QCOMPARE(http("/api/devices", {}).first, 200);
        QJsonObject rpc{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}};
        auto init = http("/mcp", rpc);
        QCOMPARE(init.first, 200);
        QVERIFY(init.second.object().value("result")["capabilities"].isObject());
        rpc["method"] = "tools/list";
        auto listing = http("/mcp", rpc);
        QVERIFY(listing.second.toJson().contains("query_history"));
        QVERIFY(!listing.second.toJson().contains("write_register"));
        QVERIFY(listing.second.toJson().contains("get_debug_snapshot"));
        QVERIFY(!QJsonDocument(Operations::tools()).toJson().contains("get_debug_snapshot"));
        rpc["method"] = "tools/call";
        rpc["params"] = QJsonObject{{"name", "get_debug_snapshot"}, {"arguments", QJsonObject{{"limit", 2}}}};
        QCOMPARE(http("/mcp", rpc, true).first, 403);
        const auto debugReply = http("/mcp", rpc).second.object().value("result");
        QVERIFY(!debugReply["isError"].toBool(true));
        const auto snapshot = QJsonDocument::fromJson(debugReply["content"][0]["text"].toString().toUtf8()).object();
        QVERIFY(snapshot["events"].toArray().size() <= 2);
        QVERIFY(!snapshot["footer"].toObject().contains("sample"));
        QVERIFY(snapshot["footer"].toObject().contains("connection"));
        QVERIFY(!snapshot["footer"].toObject().contains("modbus"));
        QVERIFY(!snapshot["footer"]["storage"]["visible"].toBool(true));
        QVERIFY(snapshot["storage"]["lastSampleMs"].isDouble());
        QCOMPARE(snapshot["storage"]["inFlight"].toInt(), 0);
        QVERIFY(!snapshot["build"].toString().isEmpty());
        rpc["params"] = QJsonObject{{"name", "write_register"}};
        QVERIFY(http("/mcp", rpc).second.object().contains("error"));
        rpc["params"] = QJsonObject{{"name", "list_devices"}};
        QVERIFY(http("/mcp", rpc).second.toJson().contains("isError"));
        QWebSocket ws;
        QSignalSpy received(&ws, &QWebSocket::textMessageReceived);
        QNetworkRequest socketReq{QUrl("ws://127.0.0.1:" + QString::number(server.port(false)) + "/ws")};
        ws.open(socketReq);
        QTRY_VERIFY(ws.isValid());
        server.publish({{"type", "samples"}});
        QTRY_VERIFY(!received.isEmpty());
        ws.close();
        server.stop();
        QJsonValue data;
        QString error;
        auto done = [&](QJsonValue v, QString s) {
            data = v;
            error = s;
        };
        op.call("create_device", {{"name", "Test"}, {"transport", "demo"}}, done);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        int id = data["id"].toInt();
        QVERIFY(id > 0);
        auto rev = data["expected"].toString();
        op.call("create_group", {{"device_id", id}, {"name", "g"}, {"start_address", 10}, {"quantity", 3}},
                done);
        QVERIFY(error.isEmpty());
        op.call("update_device", {{"device_id", id}, {"expected", rev}, {"name", "stale"}}, done);
        QVERIFY(!error.isEmpty());
        op.call("set_device_active", {{"device_id", id}, {"active", true}}, done);
        QVERIFY(error.isEmpty());
        op.call("read_register", {{"device_id", id}, {"address", 10}}, done);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        // The demo signal is 480 + 90 * sin(t * .34). Its first sample can already
        // have advanced while the project tree and views were being initialized.
        QCOMPARE(data["address"].toInt(), 10);
        const int raw = data["rawValue"].toInt();
        QVERIFY(raw >= 390 && raw <= 570);
        QCOMPARE(data["raw"].toString(), QString::number(raw));
        QCOMPARE(data["words"].toString(), hex(raw));
        op.call("start_recording", {{"device_id", id}, {"duration_ms", 150}, {"interval_ms", 20}}, done);
        QVERIFY(error.isEmpty());
        auto recording = data["recording_id"].toString();
        QTest::qWait(250);
        op.call("get_recording_page", {{"recording_id", recording}}, done);
        QVERIFY(error.isEmpty());
        QVERIFY(data["count"].toInt() > 0);
        op.call("set_device_active", {{"device_id", id}, {"active", false}}, done);
        QVERIFY(error.isEmpty());
        QTcpServer tempPort;
        QVERIFY(tempPort.listen(QHostAddress::LocalHost, 0));
        int port = tempPort.serverPort();
        tempPort.close();
        op.call(
            "create_device",
            {{"name", "Slave"}, {"transport", "tcp"}, {"mode", "slave"}, {"ip", "127.0.0.1"}, {"port", port}},
            done);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        id = data["id"].toInt();
        op.call("create_group",
                {{"device_id", id}, {"name", "Holding"}, {"start_address", 4096}, {"quantity", 2}}, done);
        QVERIFY(error.isEmpty());
        op.call("set_device_active", {{"device_id", id}, {"active", true}}, done);
        QVERIFY(error.isEmpty());
        op.call("write_register", {{"device_id", id}, {"address", 4096}, {"value", 1}}, done);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(data["ok"].toBool());
        op.call("read_register", {{"device_id", id}, {"address", 4096}}, done);
        QCOMPARE(data["raw"].toString(), "1");
        op.call("create_register", {{"group_id", 45}, {"start_address", 4097}}, done);
        QVERIFY(!error.isEmpty());
        op.call("set_device_active", {{"device_id", id}, {"active", false}}, done);
        QVERIFY(error.isEmpty());
        w.close();
    }
    void assistant() {
        QTemporaryDir dir;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        auto path = dir.filePath("layout.ini");
        Assistant panel(path, [] { return "mockReading123"; });
        QString providerError;
        panel.service(
            "save_provider",
            {{"id", "test"},
             {"provider", "custom"},
             {"url", "http://127.0.0.1:" + QString::number(server.serverPort()) + "/v1/chat/completions"},
             {"model", "fixture"},
             {"stream", false}},
            [&](QJsonValue, QString e) { providerError = e; });
        QVERIFY2(providerError.isEmpty(), qPrintable(providerError));
        auto prompt = panel.findChild<QPlainTextEdit *>("prompt");
        auto send = panel.findChild<QPushButton *>("primary");
        QVERIFY(prompt && send);
        QByteArray raw;
        int requests = 0;
        connect(&server, &QTcpServer::newConnection, &panel, [&] {
            auto socket = server.nextPendingConnection();
            raw.clear();
            connect(socket, &QTcpSocket::readyRead, &panel, [&, socket] {
                raw += socket->readAll();
                auto body = raw.indexOf("\r\n\r\n");
                if (body < 0 || !QJsonDocument::fromJson(raw.mid(body + 4)).isObject())
                    return;
                QByteArray reply = R"({"choices":[{"message":{"content":"mockReply"}}]})";
                ++requests;
                if (requests == 2)
                    reply =
                        R"({"choices":[{"message":{"role":"assistant","tool_calls":[{"id":"abc","type":"function","function":{"name":"list_devices","arguments":"{}"}}]}}]})";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: "
                              "close\r\nContent-Length: " +
                              QByteArray::number(reply.size()) + "\r\n\r\n" + reply);
                socket->disconnectFromHost();
            });
        });
        prompt->setPlainText("hello");
        send->click();
        QTRY_VERIFY_WITH_TIMEOUT(
            panel.findChild<QPlainTextEdit *>("conversation")->toPlainText().contains("mockReply"), 5000);
        QVERIFY(raw.contains("hello"));
        QVERIFY(!raw.contains("mockReading123"));
        QVERIFY(!raw.toLower().contains("authorization:"));
        panel.invoke = [](QString n, QJsonObject, Reply cb) {
            cb(QJsonObject{{"test", n + "-returned"}}, {});
        };
        panel.findChild<QCheckBox *>("allowTools")->setChecked(true);
        prompt->setPlainText("查询");
        send->click();
        QTRY_COMPARE_WITH_TIMEOUT(requests, 3, 5000);
        QVERIFY(raw.contains("list_devices-returned"));
        QVERIFY(raw.contains("tool_call_id"));
        QTRY_VERIFY(prompt->toPlainText().isEmpty());
    }
    void panelControls() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        for (const auto name : {"assistant", "diagnostics"}) {
            auto dock = w.findChild<QDockWidget *>(name);
            QVERIFY(dock && dock->titleBarWidget());
            auto header = dock->titleBarWidget();
            auto pop = header->findChild<QAbstractButton *>("dockFloat");
            auto close = header->findChild<QAbstractButton *>("dockClose");
            QVERIFY(pop && close);
            dock->toggleViewAction()->trigger();
            QTRY_VERIFY(dock->isVisible() && header->isVisible());
            const auto area = w.dockWidgetArea(dock);
            for (auto b : {pop, close}) {
                QVERIFY(b->width() >= 32 && b->height() >= 32);
                QVERIFY(header->rect().contains(b->geometry()));
                QVERIFY(!b->accessibleName().isEmpty());
            }
            QVERIFY(pop->geometry().right() + 4 < close->geometry().left());
            auto preview = [&] {
                if (qEnvironmentVariableIsSet("PS_SCREENSHOTS") && dock->objectName() == "assistant") {
                    const auto path = w.isDark() ? "assistant-controls.png" : "assistant-controls-light.png";
                    QVERIFY(header->grab().save(path));
                }
            };
            preview();
            w.action("theme");
            preview();
            w.action("theme");
            QTest::mouseClick(pop, Qt::LeftButton, Qt::NoModifier, QPoint(4, 5));
            QTRY_VERIFY(dock->isFloating());
            QCOMPARE(pop->accessibleName(), "停靠回主窗口");
            QTest::mouseClick(pop, Qt::LeftButton);
            QTRY_VERIFY(!dock->isFloating());
            QCOMPARE(w.dockWidgetArea(dock), area);
            QTest::mouseClick(close, Qt::LeftButton, Qt::NoModifier, QPoint(5, 4));
            QTRY_VERIFY(!dock->isVisible());
            QVERIFY(!dock->toggleViewAction()->isChecked());
            QVERIFY(w.isVisible());
        }
    }
    void workspaceDocks() {
        QTemporaryDir dir;
        QString error;
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        auto projects = w.findChild<QDockWidget *>("projectRailDock");
        auto curve = w.findChild<QDockWidget *>("liveCurveDock");
        auto log = w.findChild<QDockWidget *>("diagnostics");
        auto view = w.findChild<QAction *>("toggleLivePlot");
        auto live = w.findChild<Live *>();
        QVERIFY(projects && curve && log && view && live);
        QVERIFY(!projects->isVisible() && !curve->isVisible());
        auto close = curve->findChild<QAbstractButton *>("dockClose");
        auto detach = curve->findChild<QAbstractButton *>("dockFloat");
        auto enlarge = curve->findChild<QToolButton *>("enlargeLive");
        auto raw = curve->findChild<QToolButton *>("curveRaw");
        auto title = curve->findChild<QLabel *>("dockTitle");
        QVERIFY(close && detach && enlarge && raw && title);
        auto take = [&](QString path) {
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                QTest::qWait(220);
                QVERIFY(w.grab().save(path + ".png"));
            }
        };
        w.action("demo");
        QTRY_VERIFY(curve->isVisible() && projects->isVisible() && view->isChecked());
        QTRY_VERIFY(curve->height() > 160 && w.centralWidget()->height() > 150);
        QTRY_COMPARE(projects->width(), 228);
        const auto rail = projects->geometry();
        QVERIFY(rail.bottom() >= w.statusBar()->y() - 2);
        QVERIFY(curve->x() > rail.right());
        auto verifyControls = [&] {
            auto header = curve->titleBarWidget();
            QVERIFY(title->geometry().right() < detach->x());
            QVERIFY(detach->geometry().right() + 4 < close->x());
            QVERIFY(close->width() >= 32 && close->height() >= 32);
            QCOMPARE(header->rect().right() - close->geometry().right(), header->layout()->contentsMargins().right());
        };
        verifyControls();
        const auto traces = live->traceCount();
        QVERIFY(traces > 0);
        take("curve-main");
        QTest::mouseClick(raw, Qt::LeftButton);
        QVERIFY(live->useRaw());
        const int normal = curve->height();
        QTest::mouseClick(enlarge, Qt::LeftButton);
        QTRY_VERIFY(curve->height() > normal + 100);
        QCOMPARE(projects->geometry(), rail);
        take("curve-enlarged");
        QTest::mouseClick(enlarge, Qt::LeftButton);
        QTRY_VERIFY(qAbs(curve->height() - normal) < 5);
        w.action("diagnostics");
        QTRY_VERIFY(log->isVisible() && log->x() > rail.right() && curve->x() > rail.right());
        QTRY_COMPARE(projects->geometry(), rail);
        QTRY_VERIFY(!curve->geometry().intersects(log->geometry()));
        take("curve-and-log");
        QTest::mouseClick(detach, Qt::LeftButton);
        QTRY_VERIFY(curve->isFloating() && curve->isVisible());
        verifyControls();
        QVERIFY(view->isChecked());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(160);
            QVERIFY(curve->grab().save("curve-floating.png"));
        }
        QTest::mouseClick(detach, Qt::LeftButton);
        QTRY_VERIFY(!curve->isFloating() && curve->isVisible());
        QTest::mouseClick(close, Qt::LeftButton);
        QTRY_VERIFY(!view->isChecked() && !live->plotVisible() && !curve->isVisible());
        QVERIFY(log->isVisible());
        QCOMPARE(projects->geometry(), rail);
        take("log-only");
        view->trigger();
        QTRY_VERIFY(curve->isVisible());
        QCOMPARE(live->traceCount(), traces);
        QVERIFY(live->useRaw());
        w.go(5);
        QTRY_VERIFY(!curve->isVisible() && live->plotVisible() && log->isVisible());
        w.go(0);
        QTRY_VERIFY(curve->isVisible() && view->isChecked());
        const auto key = live->roleNames().key("pointKey");
        for (int i = 2; i <= 4; ++i)
            live->toggleCurve(live->data(live->index(i), key).toString());
        QCOMPARE(live->traceCount(), 4);
        w.resize(900, 610);
        QTRY_VERIFY(curve->x() > projects->geometry().right() && log->x() > projects->geometry().right());
        QTRY_VERIFY(w.centralWidget()->height() >= 184 && curve->widget()->height() >= 128);
        QTRY_VERIFY(curve->findChild<QLabel *>("curveCount")->width() < 80);
        take("curve-small");
        for (int i = 2; i <= 4; ++i)
            live->toggleCurve(live->data(live->index(i), key).toString());
        w.setSidebar(false);
        QTRY_VERIFY(curve->x() < 5 && log->x() < 5);
        w.setSidebar(true);
        QTRY_VERIFY(curve->x() > projects->geometry().right() && log->x() > projects->geometry().right());
        QTest::mouseClick(detach, Qt::LeftButton);
        QTRY_VERIFY(curve->isFloating());
        QTest::mouseClick(close, Qt::LeftButton);
        QTRY_VERIFY(!curve->isVisible() && !view->isChecked());
        QCOMPARE(live->traceCount(), traces);
        w.action("toggle");
        QVERIFY(w.close());
    }
    void restoreWorkspaceDocks() {
        QTemporaryDir dir;
        QString error;
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            w.show();
            w.action("demo");
            w.action("toggle");
            w.setSideWidth(265);
            auto rail = w.findChild<QDockWidget *>("projectRailDock");
            auto curve = w.findChild<QDockWidget *>("liveCurveDock");
            QVERIFY(rail && curve);
            QTRY_COMPARE(rail->width(), 265);
            auto tree = w.findChild<QQuickWidget *>("projectRail")->rootObject();
            QVariant expanded;
            QVERIFY(QMetaObject::invokeMethod(tree, "isExpanded", Q_RETURN_ARG(QVariant, expanded),
                                              Q_ARG(QVariant, QVariant(w.deviceId()))));
            QVERIFY(expanded.toBool());
            QVERIFY(QMetaObject::invokeMethod(tree, "toggleExpanded", Q_ARG(QVariant, QVariant(w.deviceId()))));
            QVERIFY(!w.findChild<Projects *>()->expanded(w.deviceId()));
            w.action("diagnostics");
            curve->close();
            QVERIFY(!w.findChild<Live *>()->plotVisible());
            QVERIFY(w.close());
        }
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        auto rail = w.findChild<QDockWidget *>("projectRailDock");
        auto curve = w.findChild<QDockWidget *>("liveCurveDock");
        auto log = w.findChild<QDockWidget *>("diagnostics");
        auto view = w.findChild<QAction *>("toggleLivePlot");
        QVERIFY(rail && curve && log && view);
        QTRY_VERIFY(rail->isVisible() && log->isVisible() && !curve->isVisible());
        QTRY_COMPARE(rail->width(), 265);
        auto tree = w.findChild<QQuickWidget *>("projectRail")->rootObject();
        QVariant expanded;
        QVERIFY(QMetaObject::invokeMethod(tree, "isExpanded", Q_RETURN_ARG(QVariant, expanded),
                                          Q_ARG(QVariant, QVariant(w.deviceId()))));
        QVERIFY(!expanded.toBool());
        QVERIFY(!view->isChecked());
        view->trigger();
        QTRY_VERIFY(curve->isVisible() && curve->x() > rail->geometry().right());
        QVERIFY(log->x() > rail->geometry().right());
        QVERIFY(rail->geometry().bottom() >= w.statusBar()->y() - 2);
        QVERIFY(w.close());
    }

    void welcomeAlignment() {
        QTemporaryDir tmp;
        Window w(tmp.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        auto surface = w.findChild<QQuickWidget *>("workbench");
        QVERIFY(surface && surface->rootObject());
        for (const auto size : {QSize(1360, 850), QSize(879, 571), QSize(800, 520)}) {
            w.resize(size);
            QTRY_COMPARE(surface->width(), w.width());
            for (const auto name :
                 {"welcomeLogo", "welcomeTitle", "welcomeBadge", "welcomeDescription", "welcomeActions"}) {
                auto item = surface->rootObject()->findChild<QQuickItem *>(name);
                QVERIFY2(item && item->isVisible(), name);
                QTRY_VERIFY(item->width() > 0);
                QTRY_VERIFY2(
                    qAbs(item->mapToScene(item->boundingRect().center()).x() - surface->width() / 2.0) <= 1.0,
                    name);
            }
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                QTest::qWait(100);
                QVERIFY(w.grab().save(QString("welcome-%1.png").arg(size.width())));
            }
            w.action("theme");
        }
    }
    void globalSettings() {
        QTemporaryDir tmp;
        Window w(tmp.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.enableTray();
        w.show();
        auto settings = w.findChild<QMenu *>("settingsMenu");
        QVERIFY(settings && !w.deviceId());
        QVERIFY(settings->findChild<QMenu *>("closeBehavior"));
        auto surface = w.findChild<QQuickWidget *>("workbench");
        auto rail = w.findChild<QQuickWidget *>("projectRail");
        QVERIFY(surface && surface->rootObject() && rail && rail->rootObject());
        auto welcome = surface->rootObject()->findChild<QQuickItem *>("softwareSettings");
        auto gear = rail->rootObject()->findChild<QQuickItem *>("softwareSettings");
        auto list = rail->rootObject()->findChild<QQuickItem *>("projectList");
        QVERIFY(welcome && gear && list);
        QVERIFY(welcome->isVisible() && !rail->isVisible());
        QCOMPARE(gear->property("text").toString(), "设置");
        QVERIFY(!w.statusBar()->findChild<QObject *>("softwareSettings"));
        QVERIFY(!w.menuWidget()->findChild<QMenu *>("settingsMenu"));
        auto tap = [&](QQuickWidget *host, QQuickItem *entry) {
            QTest::mouseClick(host, Qt::LeftButton, Qt::NoModifier,
                              entry->mapToScene(entry->boundingRect().center()).toPoint());
            QTRY_VERIFY(settings->isVisible());
            const auto corner = host->mapToGlobal(entry->mapToScene(QPointF()).toPoint());
            QVERIFY(settings->geometry().bottom() <= corner.y());
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                QVERIFY(settings->grab().save("software-settings.png"));
            QTest::keyClick(settings, Qt::Key_Escape);
            QTRY_VERIFY(!settings->isVisible());
        };
        tap(surface, welcome);
        w.activateWindow();
        QTRY_VERIFY(w.isActiveWindow());
        QTest::keyClick(&w, Qt::Key_Comma, Qt::ControlModifier);
        QTRY_VERIFY(settings->isVisible());
        QTest::keyClick(settings, Qt::Key_Escape);
        QTRY_VERIFY(!settings->isVisible());
        auto check = [&](const QString &name, const QString &title) {
            QAction *entry = nullptr;
            for (auto action : settings->actions())
                if (action->text() == name)
                    entry = action;
            QVERIFY(entry && entry->isEnabled());
            QString observed;
            QTimer dismiss;
            dismiss.setSingleShot(true);
            connect(&dismiss, &QTimer::timeout, &w, [&] {
                if (auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                    observed = dialog->windowTitle();
                    dialog->reject();
                }
            });
            dismiss.start(50);
            entry->trigger();
            QCOMPARE(observed, title);
        };
        check("AI 助手设置…", "AI 助手设置");
        check("API 和 MCP 服务…", "REST · WebSocket · MCP");
        check("自动备份和数据保留…", "自动备份和数据保留");
        w.resize(800, 560);
        w.action("demo");
        QTRY_VERIFY(rail->isVisible() && gear->isVisible() && !welcome->isVisible());
        QTRY_VERIFY(gear->height() >= 30 && gear->width() >= rail->width() - 16);
        const auto y = gear->y();
        QVERIFY(y + gear->height() <= rail->height() && y + gear->height() >= rail->height() - 10);
        QVERIFY(list->y() + list->height() <= y);
        tap(rail, gear);
        for (int i = 0; i < 3; ++i) {
            w.setProjectRunning(w.deviceId(), false);
            w.action("demo");
        }
        QTRY_COMPARE(list->property("count").toInt(), 4);
        QVERIFY(QMetaObject::invokeMethod(list, "forceLayout"));
        QTRY_VERIFY(list->property("contentHeight").toReal() > list->height() + 100);
        const auto start = list->property("originY").toReal();
        QVERIFY(list->setProperty("contentY", start + 100));
        QTest::qWait(100);
        QVERIFY(list->property("contentY").toReal() > list->property("originY").toReal());
        QCOMPARE(gear->y(), y);
        QVERIFY(gear->isVisible());
        tap(rail, gear);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(rail->grab().save("sidebar-settings.png"));
        w.setSidebar(false);
        QTRY_VERIFY(!rail->isVisible());
        w.activateWindow();
        QTRY_VERIFY(w.isActiveWindow());
        QTest::keyClick(&w, Qt::Key_Comma, Qt::ControlModifier);
        QTRY_VERIFY(settings->isVisible());
        QTest::keyClick(settings, Qt::Key_Escape);
        QTRY_VERIFY(!settings->isVisible());
    }
    void projectContextMenu() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        w.action("demo");
        auto rail = w.findChild<QQuickWidget *>("projectRail");
        QVERIFY(rail && rail->isVisible());
        auto id = w.deviceId();
        auto pos = [&](QString key, qreal x) {
            const auto name = key + QString::number(id);
            QList<QQuickItem *> list{rail->rootObject()};
            while (!list.isEmpty()) {
                auto item = list.takeFirst();
                if (item->objectName() == name && item->isVisible() && item->width() > 0)
                    return item->mapToScene(QPointF(x, item->height() / 2)).toPoint();
                list.append(item->childItems());
            }
            return QPoint();
        };
        const auto header = [&] { return pos("projectHeader", 46); };
        auto popup = [] { return qobject_cast<QMenu *>(QApplication::activePopupWidget()); };
        QTRY_VERIFY(!header().isNull());
        const auto at = header();
        // If a popup runs a nested event loop during press, a device status
        // update can rebuild its QML delegate before the handler has returned.
        bool nested = false;
        QTimer guard;
        guard.setSingleShot(true);
        connect(&guard, &QTimer::timeout, &w, [&] {
            nested = true;
            w.action("toggle");
            QTest::qWait(120);
            if (popup())
                popup()->close();
        });
        guard.start(100);
        QTest::mousePress(rail, Qt::RightButton, {}, at);
        guard.stop();
        QVERIFY(!nested && !popup());
        QTest::mouseRelease(rail, Qt::RightButton, {}, at);
        QTRY_VERIFY(popup());
        const auto projectActions = popup()->actions();
        QCOMPARE(projectActions.at(0)->text(), "工程设置…");
        QCOMPARE(projectActions.at(1)->text(), "通信设置…");
        QCOMPARE(projectActions.at(2)->text(), "打开所在目录");
        QVERIFY(!projectActions.at(2)->isEnabled()); // Unsaved demonstration project.
        QVERIFY(projectActions.at(0)->isEnabled() && projectActions.at(1)->isEnabled());
        for (auto action : projectActions)
            QVERIFY(!action->text().contains("HMI") && !action->text().contains("QML"));
        QVERIFY(!projectActions.last()->isEnabled());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(popup()->grab().save("project-actions.png"));
        w.action("toggle");
        QTest::qWait(120);
        QVERIFY(popup());
        QVERIFY(popup()->actions().last()->isEnabled());
        QTest::keyClick(popup(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());
        for (int i = 0; i < 4; ++i) {
            QTRY_VERIFY(!header().isNull());
            QTest::mouseClick(rail, Qt::RightButton, {}, header());
            QTRY_VERIFY(popup());
            QVERIFY(popup()->actions().first()->isEnabled());
            QTest::keyClick(popup(), Qt::Key_Escape);
            QTRY_VERIFY(!popup());
        }
        QTRY_VERIFY(!pos("projectMenu", 10).isNull());
        QTest::mouseClick(rail, Qt::LeftButton, {}, pos("projectMenu", 10));
        QTRY_VERIFY(popup());
        bool opened = false;
        QTimer::singleShot(100, &w, [&] {
            auto dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dlg);
            QTimer::singleShot(1000, dlg, &QDialog::reject);
            QCOMPARE(dlg->objectName(), "projectSettings");
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                QVERIFY(dlg->grab().save("project-settings.png"));
            for (auto button : dlg->findChildren<QPushButton *>()) {
                if (button->text() == "创建组件式 HMI") {
                    opened = true;
                    button->click();
                    return;
                }
            }
            QFAIL("No HMI entry for a new project");
        });
        QTest::mouseClick(popup(), Qt::LeftButton, {},
                          popup()->actionGeometry(popup()->actions().first()).center());
        QTRY_VERIFY(opened);
        QTRY_COMPARE(w.pageIndex(), 1);
        QVERIFY(w.close());
    }
    void openProjectDirectory() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        auto projects = w.findChild<Projects *>();
        QVERIFY(projects);
        w.action("demo");
        const auto first = w.deviceId();
        const auto entry = dir.filePath("工程 #1/一号.psproj");
        QVERIFY2(projects->saveFile(entry), qPrintable(projects->error()));
        w.action("demo");
        QVERIFY(w.deviceId() != first);
        QVERIFY2(projects->saveFile(dir.filePath("另一个工程/二号.psproj")), qPrintable(projects->error()));

        // Intercept the desktop handoff so the test never opens a real Explorer window.
        QSignalSpy urls(this, &StationTests::directoryRequested);
        QDesktopServices::setUrlHandler("file", this, "directoryRequested");
        const auto cleanup = qScopeGuard([] { QDesktopServices::unsetUrlHandler("file"); });
        w.deviceMenu(first);
        QTRY_VERIFY(QApplication::activePopupWidget());
        auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        auto folder = menu->actions().at(2);
        QCOMPARE(folder->text(), "打开所在目录");
        QVERIFY(folder->isEnabled());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(menu->grab().save("project-folder-menu.png"));
        QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(folder).center());
        QTRY_COMPARE(urls.size(), 1);
        QCOMPARE(urls.first().first().toUrl(), QUrl::fromLocalFile(QFileInfo(entry).canonicalPath()));
        QVERIFY(w.close());
    }
    void stableFooter() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.resize(880, 560);
        w.show();
        w.action("demo");
        auto parts = w.statusBar()->findChildren<QToolButton *>("footerItem");
        auto part = [&](const QString &title) -> QToolButton * {
            for (auto b : parts)
                if (b->text().contains(title))
                    return b;
            return nullptr;
        };
        auto *link = part("模拟运行");
        auto *context = part("实时观测");
        QVERIFY(link && context && part("告警"));
        QVERIFY(!part("采样") && !part("历史已保存") && !part("存储已就绪"));
        QCOMPARE(context->contextMenuPolicy(), Qt::ActionsContextMenu);
        QCOMPARE(context->actions().size(), 2);
        QCOMPARE(context->actions().first()->text(), "历史数据");
        QCOMPARE(context->actions().last()->text(), "数据管理");
        Operations op(&w);
        auto snapshot = [&] {
            QJsonObject state;
            op.call("get_debug_snapshot", {{"limit", 1}}, [&](QJsonValue result, QString) {
                state = result.toObject();
            });
            return state;
        };
        // Verify real writes are still completing while the normal footer stays quiet.
        QTRY_VERIFY(snapshot().value("storage")["lastSavedSampleMs"].toInteger() > 0);
        const auto first = snapshot().value("storage")["lastSavedSampleMs"].toInteger();
        QSet<int> positions;
        QSet<QString> labels;
        auto capture = [&] {
            positions.insert(link->x());
            for (auto *b : parts)
                if (b->isVisible())
                    labels.insert(b->text());
        };
        capture();
        QTimer observe;
        connect(&observe, &QTimer::timeout, &w, capture);
        observe.start(10);
        QTRY_VERIFY(snapshot().value("storage")["lastSavedSampleMs"].toInteger() > first);
        observe.stop();
        const auto state = snapshot();
        QVERIFY(state["storage"]["lastSampleMs"].toInteger() >= state["storage"]["lastSavedSampleMs"].toInteger());
        QVERIFY(!state["footer"]["storage"]["visible"].toBool(true));
        QCOMPARE(positions.size(), 1);
        for (const auto &text : labels)
            QVERIFY2(!text.startsWith("采样") && !text.startsWith("历史已保存"), qPrintable(text));
        for (auto *b : parts)
            if (b->isVisible())
                QVERIFY(w.statusBar()->rect().contains(b->geometry()));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(w.statusBar()->grab().save("footer.png"));
        QVERIFY(w.close());
    }

    void footerWriteError() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        // The database is opened lazily. A directory at its path makes this test's write fail.
        QVERIFY(QDir().mkdir(dir.filePath("history.duckdb")));
        w.show();
        QTimer dismiss;
        connect(&dismiss, &QTimer::timeout, &w, [&] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                box->accept();
        });
        dismiss.start(20);
        w.action("demo");
        auto *footer = w.statusBar();
        auto failed = [&]() -> QToolButton * {
            for (auto *item : footer->findChildren<QToolButton *>("footerItem"))
                if (item->isVisible() && item->text().contains("条待核对"))
                    return item;
            return nullptr;
        };
        QTRY_VERIFY(failed());
        QVERIFY(failed()->text().contains("历史写入失败"));
        QVERIFY(failed()->toolTip().contains("history.duckdb"));
        QVERIFY(!w.running() && w.hasFailure());
        QStringList labels;
        for (auto *item : footer->findChildren<QToolButton *>("footerItem"))
            if (item->isVisible())
                labels << item->text();
        QCOMPARE(labels.filter("历史写入失败").size(), 1);
        QCOMPARE(labels.filter("采集已停止").size(), 1);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(footer->grab().save("footer-error.png"));
    }

    void manyCurves() {
        Plot plot;
        plot.setSize({760, 280});
        QList<Trace> lines;
        QSet<QRgb> colors;
        for (int i = 0; i < 64; ++i) {
            const auto color = Plot::traceColor(i);
            QVERIFY(color.isValid());
            colors.insert(color.rgb());
            lines << Trace{QString::number(i),
                           "点位 " + QString::number(i),
                           "V",
                           {{0, double(i)}, {60000, double(i)}},
                           color};
        }
        QCOMPARE(colors.size(), lines.size());
        plot.setLines(lines, false, true);
        auto render = [&] {
            QImage image(760, 280, QImage::Format_ARGB32_Premultiplied);
            QPainter painter(&image);
            plot.paint(&painter);
            painter.end();
            return image;
        };
        const auto page1 = render();
        const auto full = plot.viewBounds();
        const auto area = plot.plotArea().toAlignedRect();
        QVERIFY(area.height() > 100);
        const QPointF pos(60, 267);
        QWheelEvent wheel(pos, pos, {}, {0, -120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        plot.wheelEvent(&wheel);
        QVERIFY(wheel.isAccepted());
        const auto page2 = render();
        QVERIFY(page1 != page2);
        QCOMPARE(plot.viewBounds(), full);
        QVERIFY(page1.copy(area) == page2.copy(area));
        plot.setLines(lines, false, true);
        QVERIFY(render() == page2);
        QWheelEvent back(pos, pos, {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        plot.wheelEvent(&back);
        QVERIFY(render() == page1);
    }

    void plotTicks() {
        Plot plot;
        plot.setSize({1000, 300});
        QImage image(1000, 300, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&image);
        Trace line{"a", "频率", "Hz", {{0, 0}, {30000, 0}, {60000, 0}}, Qt::blue};
        plot.setLines({line}, true);
        plot.paint(&painter);
        const auto full = plot.viewBounds();
        QCOMPARE(plot.tickSpacing(), QSizeF(10000, .5));
        QVERIFY(!plot.setTickSpacing(.1, 5));
        QVERIFY(!plot.setTickSpacing(1000, -2));
        QCOMPARE(plot.viewBounds(), full);
        QVERIFY(plot.setTickSpacing(0, .25));
        QCOMPARE(plot.tickSpacing(), QSizeF(10000, .25));
        QCOMPARE(plot.viewBounds().width(), full.width());
        QVERIFY(plot.setTickSpacing(2000, 0));
        QCOMPARE(plot.tickSpacing(), QSizeF(2000, .5));
        QCOMPARE(plot.viewBounds().height(), full.height());
        plot.resetView();
        QCOMPARE(plot.viewBounds(), full);

        line.points = {{0, 1000}, {29000, 10}, {31000, 16}, {60000, 2000}};
        plot.setLines({line});
        QVERIFY(plot.setTickSpacing(1000, 100));
        const auto before = plot.viewBounds();
        plot.fitY();
        QCOMPARE(plot.viewBounds().width(), before.width());
        QCOMPARE(plot.viewBounds().left(), before.left());
        QVERIFY(plot.viewBounds().top() < 10 && plot.viewBounds().bottom() > 16);
        QVERIFY(plot.viewBounds().height() < 10);
        plot.resetView();
        plot.setLines({line}, false, true);
        QVERIFY(plot.setTickSpacing(5000, 50));
        const auto manual = plot.viewBounds();
        line.points << QPointF(62000, 2020);
        plot.setLines({line}, false, true);
        QCOMPARE(plot.viewBounds().right(), 62000.);
        QCOMPARE(plot.viewBounds().size(), manual.size());
        QCOMPARE(plot.tickSpacing(), QSizeF(5000, 50));
    }

    void workbench() {
        QTemporaryDir dir;
        QString error;
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            w.show();
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                QTest::qWait(200);
                QVERIFY(w.grab().save("start.png"));
            }
            QVERIFY(w.windowFlags().testFlag(Qt::FramelessWindowHint));
            auto bar = w.menuWidget();
            QVERIFY(bar && bar->objectName() == "stationTitleBar");
            auto menu = bar->findChild<QMenuBar *>();
            auto enlarge = bar->findChild<QAbstractButton *>("maximizeWindow");
            auto close = bar->findChild<QAbstractButton *>("closeWindow");
            QVERIFY(!bar->findChild<QAbstractButton *>("captureToggle"));
            auto minimize = bar->findChild<QAbstractButton *>("minimizeWindow");
            QVERIFY(minimize);
            QVERIFY(menu && enlarge && close);
            QStringList menuLabels;
            for (auto entry : menu->actions())
                menuLabels << entry->text();
            QCOMPARE(menuLabels, QStringList({"文件", "视图", "AI 助手"}));
            auto view = menu->findChild<QMenu *>("viewMenu");
            auto settings = w.findChild<QMenu *>("settingsMenu");
            QVERIFY(view && settings);
            auto livePlotAction = view->findChild<QAction *>("toggleLivePlot");
            auto addTile = view->findChild<QAction *>("boardAdd");
            QVERIFY(livePlotAction && !livePlotAction->isVisible() && addTile && !addTile->isVisible());
            QCOMPARE(bar->y(), 0);
            QCOMPARE(close->geometry().right(), bar->width() - 1);
            QVERIFY(menu->geometry().right() < enlarge->x());
            for (auto action : menu->actions())
                QVERIFY(menu->rect().contains(menu->actionGeometry(action)));
            enlarge->click();
            QTRY_VERIFY(w.isMaximized());
            QCOMPARE(enlarge->accessibleName(), "还原");
            QTest::mouseDClick(bar, Qt::LeftButton, Qt::NoModifier, bar->rect().center());
            QTRY_VERIFY(!w.isMaximized());
            QCOMPARE(enlarge->accessibleName(), "最大化");
            auto footer = w.findChildren<QToolButton *>("footerItem");
            QCOMPARE(footer.size(), 5);
            QCOMPARE(std::count_if(footer.cbegin(), footer.cend(),
                                   [](auto *b) { return b->accessibleName() == "通信状态"; }),
                     1);
            QCOMPARE(w.statusBar()->height(), 32);
            auto surface = w.findChild<QQuickWidget *>("workbench");
            auto archive = w.findChild<Archive *>();
            auto live = w.findChild<Live *>();
            auto board = w.findChild<Board *>();
            auto rail = w.findChild<QQuickWidget *>("projectRail");
            auto curve = w.findChild<QQuickWidget *>("liveCurveView");
            auto historyView = w.findChild<QQuickWidget *>("historyCurveView");
            auto historyDock = w.findChild<QDockWidget *>("historyCurveDock");
            auto historyToggle = view->findChild<QAction *>("toggleHistoryPlot");
            QVERIFY(surface && surface->rootObject() && rail && curve && archive && live && board);
            QVERIFY(historyView && historyDock && historyToggle && !historyToggle->isVisible());
            QStringList scriptErrors;
            QObject scope;
            connect(surface->engine(), &QQmlEngine::warnings, &scope, [&](const QList<QQmlError> &warnings) {
                for (const auto &warning : warnings)
                    scriptErrors << warning.toString();
            });
            // Loader-created delegates may only have a visual parent.
            auto item = [&](const QString &name) -> QQuickItem * {
                QList<QQuickItem *> pending;
                for (auto panel : {surface, rail, curve, historyView})
                    if (panel->isVisible())
                        pending.append(panel->quickWindow()->contentItem());
                while (!pending.isEmpty()) {
                    auto current = pending.takeFirst();
                    if (!current->isVisible())
                        continue;
                    if (current->objectName() == name)
                        return current;
                    pending.append(current->childItems());
                }
                return nullptr;
            };
            auto screenshot = [&](const QString &file) {
                if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                    QVERIFY(w.grab().save(file + ".png"));
            };
            auto label = [&](const QString &key) -> QToolButton * {
                for (auto b : footer)
                    if (b->text().contains(key))
                        return b;
                return nullptr;
            };
            w.action("demo");
            QTRY_VERIFY(item("readings"));
            QTRY_COMPARE(live->rowCount(), 5);
            const auto role = live->roleNames().key("rawText", -1);
            QVERIFY(role > 0);
            QTRY_VERIFY(!live->data(live->index(1), role).toString().isEmpty());
            QTRY_VERIFY(live->data(live->index(1), role).toString() != "—");
            QTest::qWait(1100);
            screenshot("workbench");
            const auto capture = "projectToggle" + QString::number(w.deviceId());
            auto clickItem = [&](const QString &name) {
                auto button = item(name);
                QVERIFY(button && button->isEnabled());
                QTest::mouseClick(rail, Qt::LeftButton, Qt::NoModifier,
                                  button->mapToScene(button->boundingRect().center()).toPoint());
            };
            QVERIFY(item(capture) && item(capture)->property("text") == "停止");
            clickItem(capture);
            QTRY_VERIFY(!w.running());
            QTRY_VERIFY(item(capture) && item(capture)->property("text") == "启动");
            clickItem(capture);
            QTRY_VERIFY(w.running());
            QTRY_VERIFY(item(capture) && item(capture)->property("text") == "停止");

            auto openMenu = [&](QMenu *popup, const QString &file) {
                QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                                  menu->actionGeometry(popup->menuAction()).center());
                QTRY_VERIFY(popup->isVisible());
                if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                    QVERIFY(popup->grab().save(file + ".png"));
            };
            auto dismiss = [&](QMenu *popup) {
                QTest::keyClick(popup, Qt::Key_Escape);
                QTRY_VERIFY(!popup->isVisible());
                menu->setActiveAction(nullptr);
                w.activateWindow();
                surface->setFocus(Qt::MouseFocusReason);
            };
            clickItem("softwareSettings");
            QTRY_VERIFY(settings->isVisible());
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                QVERIFY(settings->grab().save("workspace-settings.png"));
            dismiss(settings);
            openMenu(view, "view-live");
            QVERIFY(livePlotAction->isVisible() && livePlotAction->isChecked() && !addTile->isVisible());
            const int traces = live->traceCount();
            QVERIFY(traces > 0 && item("liveCurveCard"));
            const auto rowsHeight = item("readings")->height();
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, view->actionGeometry(livePlotAction).center());
            QTRY_VERIFY(!view->isVisible() && !item("liveCurveCard") && !livePlotAction->isChecked());
            QTRY_VERIFY(item("readings")->height() > rowsHeight + 100);
            screenshot("live-table-only");
            menu->setActiveAction(nullptr);
            w.activateWindow();
            openMenu(view, "view-table");
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, view->actionGeometry(livePlotAction).center());
            QTRY_VERIFY(!view->isVisible() && item("liveCurveCard") && livePlotAction->isChecked());
            QCOMPARE(live->traceCount(), traces);
            menu->setActiveAction(nullptr);
            w.activateWindow();
            QVERIFY(!item("projectCommands"));
            auto file = menu->actions().first()->menu();
            QVERIFY(file && file->title() == "文件");
            QStringList entries;
            for (auto entry : file->actions())
                entries << entry->text();
            for (const auto &name :
                 {"新建工程…", "打开工程…", "最近打开的工程", "保存工程", "工程另存为…", "关闭当前工程"})
                QVERIFY2(entries.contains(name), name);
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                              menu->actionGeometry(menu->actions().first()).center());
            QTRY_VERIFY(file->isVisible());
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                QVERIFY(file->grab().save("file-menu.png"));
            QTest::keyClick(file, Qt::Key_Escape);
            QTRY_VERIFY(!file->isVisible());
            // The offscreen plugin cannot reactivate the parent after a native menu grabs the keyboard.
            menu->setActiveAction(nullptr);
            w.activateWindow();
            surface->setFocus(Qt::MouseFocusReason);
            QTRY_VERIFY(surface->hasFocus());
            QVERIFY(!item("deviceCommands"));
            auto content = item("pageContent");
            QVERIFY(content && content->y() <= 10 && content->height() >= surface->height() - 20);
            auto context = label("实时观测");
            QVERIFY(context && context->isVisible() && context->text().contains(w.deviceName()));
            QVERIFY(context->text().contains("主站") && context->text().contains(w.endpoint()));
            QTest::mouseClick(context, Qt::LeftButton);
            QTRY_VERIFY(!w.hasSidebar());
            QTest::mouseClick(context, Qt::LeftButton);
            QTRY_VERIFY(w.hasSidebar());
            auto commands = w.findChild<QMenu *>("deviceCommands");
            QVERIFY(commands && label("模拟运行"));
            QTest::mouseClick(label("模拟运行"), Qt::LeftButton);
            QTRY_VERIFY(commands->isVisible());
            QCOMPARE(commands->actions().first()->text(), "通信设置…");
            QVERIFY(commands->actions().first()->isEnabled());
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                QVERIFY(commands->grab().save("device-menu.png"));
            QTest::keyClick(commands, Qt::Key_Escape);
            QTRY_VERIFY(!commands->isVisible());

            const QStringList viewCommands{"实时曲线", "添加小组件…", "历史趋势曲线", "刷新实验列表",
                                           "刷新存储统计", "刷新固件列表"};
            auto clickTab = [&](int page) {
                auto tab = item("nav" + QString::number(page));
                QVERIFY(tab && tab->width() >= 60 && tab->height() >= 30);
                QTest::mouseClick(rail, Qt::LeftButton, Qt::NoModifier,
                                  tab->mapToScene(tab->boundingRect().center()).toPoint());
                QTRY_COMPARE(w.pageIndex(), page);
                QVERIFY(tab->property("current").toBool());
                QStringList found;
                for (auto entry : view->actions())
                    if (entry->isVisible() && viewCommands.contains(entry->text()))
                        found << entry->text();
                QCOMPARE(found, QStringList{viewCommands.at(page)});
            };
            const auto folderName = "projectHeader" + QString::number(w.deviceId());
            auto toggleFolder = [&] {
                auto header = item(folderName);
                QVERIFY(header);
                QTest::mouseClick(rail, Qt::LeftButton, Qt::NoModifier,
                                  header->mapToScene(header->boundingRect().center()).toPoint());
            };
            toggleFolder();
            QTRY_VERIFY(!item("nav0"));
            toggleFolder();
            QTRY_VERIFY(item("nav0"));
            QVERIFY(!item("nav1"));
            w.go(1);
            QCOMPARE(w.pageIndex(), 0);
            w.toggleFullScreen();
            QVERIFY(!w.isFullScreen());
            auto panels = w.findChild<Panels *>();
            QVERIFY(panels);
            panels->select(1);
            QTRY_VERIFY(item("nav1"));
            clickTab(1);
            QVERIFY(context->text().contains("HMI"));
            openMenu(view, "view-hmi");
            QVERIFY(!livePlotAction->isVisible() && addTile->isVisible());
            dismiss(view);
            panels->select(0);
            QTRY_VERIFY(item("dashboard"));
            QTRY_COMPARE(board->points().size(), 4);
            QTRY_VERIFY(board->values().size() >= 4);
            QTest::qWait(200);
            screenshot("dashboard");
            panels->select(1);
            QTRY_VERIFY2(panels->loaded(), qPrintable(panels->error()));
            QTest::qWait(200);
            screenshot("drive");
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
                const auto size = w.size();
                w.resize(980, 670);
                w.action("theme");
                QTest::qWait(250);
                screenshot("tabs-light");
                QVERIFY(context->isVisible() && context->width() >= 160);
                for (auto part : footer)
                    if (part->isVisible())
                        QVERIFY(w.statusBar()->rect().contains(part->geometry()));
                w.action("theme");
                w.resize(size);
                QTest::qWait(200);
            }
            w.toggleFullScreen();
            QTRY_VERIFY(w.isFullScreen());
            QTest::qWait(200);
            screenshot("drive-full");
            w.toggleFullScreen();
            QTRY_VERIFY(!w.isFullScreen());
            panels->select(2);
            QTRY_VERIFY2(panels->loaded(), qPrintable(panels->error()));
            QTest::qWait(200);
            screenshot("overview");
            panels->select(0);
            QVERIFY(!panels->loaded());

            clickTab(2);
            QVERIFY(!addTile->isVisible() && !livePlotAction->isVisible());
            QTRY_VERIFY(item("historyTable"));
            QTRY_COMPARE_WITH_TIMEOUT(archive->fields().size(), 4, 5000);
            QCOMPARE(archive->rows()->columnCount(), 0);
            QVERIFY(archive->selectedFields().isEmpty());
            QVERIFY(item("historyEmpty") && item("historyEmpty")->isVisible());
            QTRY_VERIFY(item("historyPointHeader") && item("historyTimeHeader"));
            QVERIFY(label("模拟运行"));
            QVERIFY(!label("采样"));
            QVERIFY(label("MCP"));
            QTRY_VERIFY(item("overlay") && item("overlay")->isEnabled());
            auto tapQuick = [&](QQuickItem *target) {
                QVERIFY(target);
                QTest::mouseClick(surface, Qt::LeftButton, Qt::NoModifier,
                                  target->mapToScene(target->boundingRect().center()).toPoint());
            };
            tapQuick(item("overlay"));
            QTRY_VERIFY(item("overlayPoint0") && item("overlayPoint1"));
            tapQuick(item("overlayPoint0"));
            QTRY_COMPARE(archive->rows()->columnCount(), 1);
            QVERIFY(archive->rows()->rowCount() >= 1);
            tapQuick(item("overlayPoint1"));
            QTRY_COMPARE(archive->rows()->columnCount(), 2);
            tapQuick(item("overlayPoint1"));
            QTRY_COMPARE(archive->rows()->columnCount(), 1);
            for (int i = 1; i <= 3; ++i) {
                auto key = "overlayPoint" + QString::number(i);
                QTRY_VERIFY(item(key));
                tapQuick(item(key));
                QTRY_COMPARE(archive->rows()->columnCount(), i + 1);
            }
            tapQuick(item("overlayDone"));
            QTRY_COMPARE(archive->historyCurveCount(), 4);
            QTRY_COMPARE(item("overlay")->property("text").toString(), QString("选择点位  4 / 4"));
            QTest::qWait(200);
            screenshot("history");
            auto plot = qobject_cast<Plot *>(item("historyPlot"));
            QVERIFY(plot);
            QTRY_VERIFY(!plot->plotArea().isEmpty());
            const auto area = plot->plotArea();
            const auto full = plot->viewBounds();
            auto plotControl = [&](const QString &name) {
                auto button = historyDock->findChild<QToolButton *>(name);
                QVERIFY(button && button->isVisible() && button->isEnabled());
                QTest::mouseClick(button, Qt::LeftButton);
            };
            plotControl("historyTicks");
            QTRY_VERIFY(QApplication::activeModalWidget());
            auto dialog = QApplication::activeModalWidget();
            QCOMPARE(dialog->objectName(), "axisSettings");
            auto time = dialog->findChild<QLineEdit *>("xTick");
            auto value = dialog->findChild<QLineEdit *>("yTick");
            auto unit = dialog->findChild<QComboBox *>("tickUnit");
            auto buttons = dialog->findChild<QDialogButtonBox *>();
            QVERIFY(time && value && unit && buttons);
            time->setText("0.5");
            unit->setCurrentIndex(unit->findData(1000));
            value->setText("500");
            if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
                QVERIFY(dialog->grab().save("axis-settings.png"));
            buttons->button(QDialogButtonBox::Ok)->click();
            QTRY_VERIFY(!QApplication::activeModalWidget());
            QCOMPARE(plot->tickSpacing(), QSizeF(500, 500));
            QTest::qWait(100);
            screenshot("history-manual");
            plotControl("historyFitY");
            QCOMPARE(plot->tickSpacing().width(), 500.);
            plotControl("historyReset");
            QCOMPARE(plot->viewBounds(), full);
            // Deliver actual widget events to the plot in the history dock.
            const auto anchor = plot->mapToScene(area.center()).toPoint();
            auto wheel = [&](QPoint position, Qt::KeyboardModifiers mods = Qt::NoModifier) {
                QWheelEvent event(position, historyView->mapToGlobal(position), {}, {0, 120}, Qt::NoButton,
                                  mods, Qt::NoScrollPhase, false);
                QApplication::sendEvent(historyView, &event);
                QVERIFY(event.isAccepted());
            };
            wheel(anchor);
            auto viewBox = plot->viewBounds();
            QVERIFY(viewBox.width() < full.width() && viewBox.height() < full.height());
            QVERIFY(std::abs(viewBox.center().x() - full.center().x()) < full.width() / area.width());
            QVERIFY(std::abs(viewBox.center().y() - full.center().y()) < full.height() / area.height());
            wheel(plot->mapToScene({area.center().x(), area.bottom() + 12}).toPoint());
            QVERIFY(plot->viewBounds().width() < viewBox.width());
            QCOMPARE(plot->viewBounds().height(), viewBox.height());
            viewBox = plot->viewBounds();
            wheel(plot->mapToScene({area.left() - 20, area.center().y()}).toPoint());
            QVERIFY(plot->viewBounds().height() < viewBox.height());
            QCOMPARE(plot->viewBounds().width(), viewBox.width());
            viewBox = plot->viewBounds();
            const auto destination = anchor + QPoint(62, 22);
            QTest::mousePress(historyView, Qt::LeftButton, Qt::NoModifier, anchor);
            QTest::mouseMove(historyView, destination);
            QTest::mouseRelease(historyView, Qt::LeftButton, Qt::NoModifier, destination);
            QVERIFY(plot->viewBounds().left() < viewBox.left());
            QVERIFY(plot->viewBounds().top() > viewBox.top());
            QCOMPARE(plot->viewBounds().size(), viewBox.size());
            QTest::qWait(80);
            screenshot("history-hover");
            QTest::mousePress(historyView, Qt::LeftButton, Qt::ShiftModifier, anchor);
            QTest::mouseMove(historyView, destination);
            QTest::mouseRelease(historyView, Qt::LeftButton, Qt::ShiftModifier, destination);
            QVERIFY(plot->viewBounds().width() < viewBox.width());
            QVERIFY(plot->viewBounds().height() < viewBox.height());
            const auto zoomed = plot->viewBounds();
            const auto tickStep = plot->tickSpacing();
            const int tableArea = surface->height();
            QVERIFY(historyToggle->isChecked() && historyDock->isVisible());
            QVERIFY(historyDock->geometry().top() > surface->geometry().bottom());
            QVERIFY(historyDock->geometry().left() >= surface->geometry().left());
            auto closeCurve = historyDock->findChild<QAbstractButton *>("dockClose");
            auto floatCurve = historyDock->findChild<QAbstractButton *>("dockFloat");
            QVERIFY(closeCurve && floatCurve);
            QTest::mouseClick(closeCurve, Qt::LeftButton);
            QTRY_VERIFY(!historyToggle->isChecked() && !historyDock->isVisible());
            QTRY_VERIFY(surface->height() > tableArea);
            QCOMPARE(archive->rows()->columnCount(), 4);
            screenshot("history-table");
            historyToggle->trigger();
            QTRY_VERIFY(historyView->isVisible() && historyToggle->isChecked());
            QTRY_COMPARE(surface->height(), tableArea);
            QCOMPARE(plot->viewBounds(), zoomed);
            QCOMPARE(plot->tickSpacing(), tickStep);
            QTest::mouseClick(floatCurve, Qt::LeftButton);
            QTRY_VERIFY(historyDock->isFloating());
            QTRY_VERIFY(surface->height() > tableArea);
            QTest::mouseClick(floatCurve, Qt::LeftButton);
            QTRY_VERIFY(!historyDock->isFloating());
            QTRY_COMPARE(surface->height(), tableArea);
            QCOMPARE(plot->viewBounds(), zoomed);
            QTest::mouseDClick(historyView, Qt::LeftButton, Qt::NoModifier, anchor);
            // Complete the double click before navigating away from the dock.
            QTest::mouseRelease(historyView, Qt::LeftButton, Qt::NoModifier, anchor);
            QTRY_COMPARE(plot->viewBounds(), full);

            archive->saveExperiment({}, "运行曲线", "模拟设备 · 首次采集", true);
            QTRY_COMPARE(w.pageIndex(), 3);
            QTRY_VERIFY(item("experimentPage"));
            QTRY_COMPARE(archive->comparisonCurveCount(), 1);
            QTest::qWait(200);
            screenshot("experiments");

            QVERIFY(!label("历史已保存"));
            context->actions().last()->trigger();
            QTRY_COMPARE(w.pageIndex(), 4);
            QTRY_VERIFY(item("storagePage"));
            QTRY_VERIFY(!archive->stats().isEmpty());
            QTest::qWait(200);
            screenshot("storage");
            clickTab(3);
            clickTab(4);
            item("nav4")->forceActiveFocus();
            QTest::keyClick(rail, Qt::Key_Up);
            QTRY_COMPARE(w.pageIndex(), 3);
            QTest::keyClick(rail, Qt::Key_Down);
            QTRY_COMPARE(w.pageIndex(), 4);
            clickTab(5);
            clickTab(0);

            QVERIFY(label("告警"));
            label("告警")->click();
            QCOMPARE(w.pageIndex(), 0);
            context->actions().first()->trigger();
            QCOMPARE(w.pageIndex(), 2);
            label("模拟运行")->click();
            QTRY_VERIFY(commands->isVisible());
            QTest::mouseClick(commands, Qt::LeftButton, Qt::NoModifier,
                              commands->actionGeometry(commands->actions().last()).center());
            QTRY_VERIFY(w.findChild<QDockWidget *>("diagnostics")->isVisible());
            QVERIFY2(scriptErrors.isEmpty(), qPrintable(scriptErrors.join('\n')));
            QVERIFY(w.close());
        }
        History h;
        h.open(dir.filePath("history.duckdb"));
        QVERIFY(h.stats({1, 1, QDateTime::currentMSecsSinceEpoch() + 1}).count >= 4);
    }
};
QTEST_MAIN(StationTests)
#include "station_tests.moc"
