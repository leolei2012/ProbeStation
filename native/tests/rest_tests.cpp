#include "window.h"
#include "gateway.h"
#include "assistant.h"
#include <QtNetwork>
#include <QtTest>
#include <QtWidgets>
using namespace ps;
using J = QJsonObject;
using A = QJsonArray;
class RestTests : public QObject {
    Q_OBJECT
  private slots:
    void resources() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        Operations op(&w);
        Assistant panel(dir.filePath("layout.ini"), [] { return QString(); });
        op.attach(&panel);
        Call handler = [&](QString action, J args, Reply done) { op.call(action, args, done); };
        Gateway ro(nullptr, handler), rw(nullptr, handler);
        QVERIFY(ro.start(false, 0, 0, false, error));
        QVERIFY(rw.start(false, 0, 0, true, error));
        QNetworkAccessManager manager;
        QJsonDocument data;
        auto request = [&](QByteArray method, QString path, J body = {}, bool readOnly = false) {
            auto port = (readOnly ? ro : rw).port(false);
            QNetworkRequest req{QUrl(QString("http://127.0.0.1:%1/api/").arg(port) + path)};
            req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            auto reply = manager.sendCustomRequest(
                req, method, body.isEmpty() ? QByteArray() : QJsonDocument(body).toJson());
            QEventLoop loop;
            connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            QTimer::singleShot(5000, &loop, &QEventLoop::quit);
            loop.exec();
            auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            data = QJsonDocument::fromJson(reply->readAll());
            reply->deleteLater();
            return status;
        };
        QCOMPARE(request("GET", "routes", {}, true), 200);
        QVERIFY(!data.toJson().contains("write_register"));
        QCOMPARE(request("POST", "devices", {}, true), 403);
        QCOMPARE(request("GET", "routes"), 200);
        QSet<QString> routes;
        for (QJsonValue entry : data.array())
            routes.insert(entry["method"].toString() + " " + entry["path"].toString());
        QCOMPARE(routes.size(), data.array().size());
        QVERIFY(routes.contains("POST /api/ai/models"));
        QVERIFY(routes.contains("GET /api/devices/:device_id/schedule"));
        QCOMPARE(request("GET", "ai/providers"), 200);
        QCOMPARE(data.object().value("providers").toArray().size(), 17);
        const auto profile = J{{"provider", "custom"},
                               {"url", "http://127.0.0.1:5050/v1/chat/completions"},
                               {"model", "demo"},
                               {"apiKey", "only-in-memory"}};
        QCOMPARE(request("PUT", "ai/providers/local", profile, true), 403);
        QCOMPARE(request("PUT", "ai/providers/local", profile), 200);
        QCOMPARE(request("GET", "ai/settings"), 200);
        QCOMPARE(data.object().value("id").toString(), "local");
        QVERIFY(data.object().value("hasKey").toBool());
        QVERIFY(!data.toJson().contains("only-in-memory"));
        QCOMPARE(request("DELETE", "ai/providers/local"), 200);
        QCOMPARE(request("GET", "ai/providers"), 200);
        QVERIFY(data.object().value("configured").toArray().isEmpty());
        QCOMPARE(request("POST", "tools/rest.get_config"), 404);
        QCOMPARE(request("GET", "devices/1?device_id=2"), 400);
        QCOMPARE(request("POST", "devices",
                         {{"name", "test"}, {"transport", "demo"}, {"pollMode", "step"}, {"frameGap", 5}}),
                 200);
        auto id = data.object().value("id").toInt();
        QVERIFY(id > 0);
        auto device = "devices/" + QString::number(id);
        auto group = "groups/" + QString::number(id) + ":1";
        QCOMPARE(request("POST", device + "/groups",
                         {{"name", "G"}, {"start_address", 1}, {"quantity", 2}, {"priority", 1}, {"frameLimit", 1}}),
                 200);
        QCOMPARE(request("GET", group), 200);
        QCOMPARE(data.object().value("group")["frameLimit"].toInt(), 1);
        const auto version = data.object().value("expected_revision");
        const J proposal{{"expected_revision", version}, {"frameLimit", 0}};
        QCOMPARE(request("POST", group + "/preview", proposal), 200);
        QCOMPARE(data.object()["frameCount"].toInt(), 1);
        QCOMPARE(data.object()["frameSizes"].toArray(), A{2});
        QCOMPARE(request("PATCH", group, {{"expected_revision", version}, {"frameLimit", 126}}), 400);
        QCOMPARE(request("GET", group), 200);
        QCOMPARE(data.object().value("group")["frameLimit"].toInt(), 1);
        QCOMPARE(request("PATCH", group, proposal), 200);
        QCOMPARE(request("GET", device + "/schedule"), 200);
        QCOMPARE(data.object().value("groups")[1]["frameLimit"].toInt(-1), 0);
        QCOMPARE(data.object().value("pollMode").toString(), "step");
        QCOMPARE(request("GET", group + "/registers"), 200);
        QCOMPARE(data.array().size(), 2);
        auto rid = data.array().first().toObject().value("register_id").toString();
        QCOMPARE(request("GET", "registers/" + rid), 200);
        auto rev = data.object().value("expected");
        QCOMPARE(request("POST", "registers/" + rid + "/alarms",
                         {{"operator", ">="}, {"threshold", 0}, {"expected_context", rev}}),
                 200);
        QCOMPARE(request("GET", "alarms"), 200);
        QCOMPARE(data.array().size(), 1);
        QCOMPARE(request("PUT", device + "/active", {{"active", true}}), 200);
        QCOMPARE(request("GET", device + "/latest"), 200);
        QVERIFY(!data.array().isEmpty());
        QCOMPARE(request("PUT", group + "/paused", {{"paused", true}}), 200);
        QCOMPARE(request("PUT", device + "/active", {{"active", false}}), 200);
        auto end = QDateTime::currentMSecsSinceEpoch();
        auto query = QString("?device_id=%1&start=0&end=%2").arg(id).arg(end + 1);
        QCOMPARE(request("GET", "history" + query), 200);
        QVERIFY(!data.object().value("rows").toArray().isEmpty());
        const auto row = data.object()["rows"].toArray().first().toObject();
        const auto sample = row["timestampMs"].toInteger();
        QCOMPARE(row["time"].toString(), clockText(sample, true));
        // The same sample must be reachable by local wall time and explicit UTC/offset timestamps.
        const auto instant = QDateTime::fromMSecsSinceEpoch(sample, QTimeZone::UTC);
        const auto local = instant.toLocalTime().toString("yyyy-MM-ddTHH:mm:ss.zzz");
        const auto withOffset = instant.toOffsetFromUtc(8 * 3600).toString(Qt::ISODateWithMs);
        for (const auto &start : {local, instant.toString(Qt::ISODateWithMs), withOffset}) {
            const auto bounds = QString("?device_id=%1&end=%2&start=").arg(id).arg(sample + 1) +
                                QString::fromLatin1(QUrl::toPercentEncoding(start));
            const auto status = request("GET", "history" + bounds);
            QVERIFY2(status == 200, qPrintable(bounds + " " + QString::fromUtf8(data.toJson())));
            QCOMPARE(data.object()["rows"].toArray().first()["timestampMs"].toInteger(), sample);
        }
        QCOMPARE(request("GET", "database"), 200);
        QCOMPARE(request("GET", "history/alarms" + query), 200);
        QVERIFY(!data.array().isEmpty());
        QCOMPARE(request("GET", "history/curve" + query + "&register_id=" + rid), 200);
        QVERIFY(!data.object().value("points").toArray().isEmpty());
        J batch{{"devices", A{id}}, {"start", 0}, {"end", end + 1}};
        QCOMPARE(request("POST", "exports/estimate", batch, true), 200);
        QVERIFY(data.array().first().toObject().value("rows").toInt() > 0);
        QCOMPARE(request("POST", "exports", batch, true), 403);
        QCOMPARE(request("POST", "exports", batch), 200);
        auto job = "exports/" + data.object().value("id").toString();
        QTRY_VERIFY(request("GET", job) == 200 && data.object().value("state") == "completed");
        QCOMPARE(request("GET", job + "/" + QString::number(id)), 200);
        QVERIFY(!data.object().value("base64").toString().isEmpty());
        QCOMPARE(request("POST", "experiments",
                         {{"device_id", id}, {"title", "test"}, {"start", 0}, {"end", end + 1}}),
                 200);
        auto experiment = "experiments/" + data.object().value("id").toString();
        QCOMPARE(request("DELETE", experiment), 400);
        QCOMPARE(request("PATCH", experiment, {{"locked", false}}), 200);
        QCOMPARE(request("DELETE", experiment), 200);
        QCOMPARE(request("POST", "firmware", {{"file", "../test.bin"}, {"base64", "YWJj"}}), 400);
        QCOMPARE(request("POST", "firmware", {{"file", "test.bin"}, {"base64", "YWJj"}}), 200);
        auto hash = data.object().value("sha256");
        QCOMPARE(request("POST", "upgrade", {{"device_id", id}, {"file", "test.bin"}, {"sha256", hash}}),
                 400);
        QCOMPARE(request("DELETE", "firmware/test.bin", {{"sha256", hash}}), 200);
        QCOMPARE(request("GET", "config"), 200);
        auto configs = data.object();
        QCOMPARE(request("POST", "config/preview", configs), 200);
        QCOMPARE(request("POST", "config/import", configs), 400);
        configs["confirm"] = true;
        QCOMPARE(request("POST", "config/import", configs), 200);
        QCOMPARE(request("GET", "devices"), 200);
        QCOMPARE(data.array().size(), 2);

        // A listening socket alone must not yield a healthy Modbus status.
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost, 0));
        QCOMPARE(request("POST", "devices",
                         {{"name", "silent"}, {"transport", "tcp"}, {"ip", "127.0.0.1"},
                          {"port", silent.serverPort()}, {"timeout", 90}, {"autoResetFailThreshold", 0}}),
                 200);
        const auto master = "devices/" + QString::number(data.object().value("id").toInt());
        QCOMPARE(request("POST", master + "/groups",
                         {{"name", "温度"}, {"start_address", 0}, {"quantity", 5}, {"frameLimit", 3}, {"chunkGap", 25}}),
                 200);
        QCOMPARE(request("GET", master + "/groups"), 200);
        auto edited = data.array().last().toObject();
        QCOMPARE(edited.value("chunkGap").toInt(), 25);
        const auto endpoint = "groups/" + edited["group_id"].toString();
        QCOMPARE(request("GET", endpoint), 200);
        const auto revision = data.object().value("expected_revision");
        QCOMPARE(request("POST", endpoint + "/preview", {{"expected_revision", revision}, {"chunkGap", 0}}), 200);
        QCOMPARE(data.object()["frameCount"].toInt(), 2);
        QCOMPARE(data.object()["effectiveChunkGapMs"].toInt(-1), 0);
        QCOMPARE(request("PATCH", endpoint, {{"expected_revision", revision}, {"chunkGap", 5001}}), 400);
        QCOMPARE(request("PATCH", endpoint, {{"expected_revision", revision}, {"chunkGap", -1}}), 200);
        QCOMPARE(request("GET", endpoint), 200);
        QCOMPARE(data.object().value("group")["chunkGap"].toInt(), -1);
        QCOMPARE(request("PUT", master + "/active", {{"active", true}}), 200);
        QTRY_VERIFY(request("GET", master + "/health", {}, true) == 200 &&
                    data.object()["failed_groups"].toInt() == 1);
        QCOMPARE(data.object()["enabled_groups"].toInt(), 1);
        QVERIFY(data.object()["transport_ready"].toBool());
        QCOMPARE(data.object()["transport_status"].toString(), "TCP 已连接");
        QCOMPARE(data.object()["modbus_status"].toString(), "Modbus 无响应");
        QVERIFY(data.object()["status"].toString().contains("温度"));
        QCOMPARE(request("PUT", master + "/active", {{"active", false}}), 200);
    }
};
QTEST_MAIN(RestTests)
#include "rest_tests.moc"
