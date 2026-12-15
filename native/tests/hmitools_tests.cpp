#include "board.h"
#include "gateway.h"
#include "panels.h"
#include "projects.h"
#include "window.h"
#include <QtNetwork>
#include <QtTest>
#include <QMessageBox>

using namespace ps;
namespace {
using J = QJsonObject;
using A = QJsonArray;
struct Fixture {
    QTemporaryDir tmp;
    Window w{tmp.path()};
    Operations ops{&w};
    Gateway gateway{nullptr, [this](QString name, J p, Reply done) { ops.call(name, p, done); }};
    QNetworkAccessManager net;
    QString error, file;
    QImage image;
    Projects *projects = nullptr;
    int id = 0;
    bool start(bool writable = true) {
        if (!w.initialize(error) || !gateway.start(false, 0, 0, writable, error))
            return false;
        projects = w.findChild<Projects *>();
        w.show();
        w.action("demo");
        id = w.deviceId();
        file = tmp.filePath("Motor/Motor.psproj");
        return projects && projects->saveFile(file);
    }
    J rpc(const QString &method, J params = {}) {
        QNetworkRequest r(QUrl("http://127.0.0.1:" + QString::number(gateway.port(true)) + "/mcp"));
        r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        r.setTransferTimeout(8000);
        auto reply = net.post(
            r, QJsonDocument(J{{"jsonrpc", "2.0"}, {"id", 42}, {"method", method}, {"params", params}})
                   .toJson());
        QEventLoop loop;
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        auto doc = QJsonDocument::fromJson(reply->readAll()).object();
        error = doc.isEmpty() ? reply->errorString() : doc.value("error")["message"].toString();
        reply->deleteLater();
        return doc["result"].toObject();
    }
    QJsonDocument call(const QString &name, J params = {}) {
        image = QImage();
        params["device_id"] = id;
        auto result = rpc("tools/call", {{"name", name}, {"arguments", params}});
        if (!error.isEmpty())
            return {};
        const auto content = result["content"].toArray();
        const auto text = content.at(0)["text"].toString();
        if (result["isError"].toBool(true)) {
            error = text.isEmpty() ? "调用失败" : text;
            return {};
        }
        if (content.size() > 1 && content.at(1)["type"] == "image" &&
            content.at(1)["mimeType"] == "image/png")
            image.loadFromData(QByteArray::fromBase64(content.at(1)["data"].toString().toLatin1()), "PNG");
        return QJsonDocument::fromJson(text.toUtf8());
    }
    J get(const QString &name, J params = {}) { return call(name, params).object(); }
    J point() { return call("list_registers").array().at(0).toObject(); }
    QString revision() { return get("list_hmi_pages")["expected"].toString(); }
    QByteArray read(const QString &relative) {
        QFile f(QFileInfo(file).dir().filePath(relative));
        return f.open(QFile::ReadOnly) ? f.readAll() : QByteArray();
    }
};
} // namespace
class HmiToolsTests final : public QObject {
    Q_OBJECT
  private slots:
    void permissions() {
        Fixture f;
        QVERIFY2(f.start(false), qPrintable(f.error));
        auto list = QJsonDocument(f.rpc("tools/list")).toJson();
        for (const auto tool :
             {"list_hmi_pages", "get_hmi_page", "list_hmi_widgets", "preview_hmi", "capture_hmi"})
            QVERIFY2(list.contains(tool), tool);
        for (const auto tool : {"create_hmi_page", "update_hmi_page"}) {
            QVERIFY(!list.contains(tool));
            f.call(tool);
            QVERIFY(f.error.contains("只读"));
        }
        auto data = f.get("list_hmi_widgets");
        QCOMPARE(data["kinds"].toObject().size(), 10);
        QVERIFY(data["qml_widgets"].toArray().size() >= 4);
        QVERIFY(f.revision().size() == 64);
    }

    void documentedPreviews() {
        Fixture f;
        QVERIFY2(f.start(false), qPrintable(f.error));
        const auto revision = f.revision();
        const auto points = f.call("list_registers").array();
        QVERIFY(points.size() >= 4);
        const auto docs =
            f.rpc("tools/call", {{"name", "get_documentation"}, {"arguments", J{{"topic", "hmi"}}}});
        QVERIFY2(!docs["isError"].toBool(true), qPrintable(f.error));
        auto markdown = docs["content"][0]["text"].toString();
        const QStringList placeholders{"频率点位key", "转速点位key", "电压点位key", "状态点位key"};
        for (int i = 0; i < placeholders.size(); ++i)
            markdown.replace(placeholders.at(i), points.at(i)["key"].toString());
        const QRegularExpression example(R"(\x60{3}json\n([\s\S]*?)\n\x60{3})");
        auto examples = example.globalMatch(markdown);
        QSet<QString> types;
        while (examples.hasNext()) {
            const auto params = QJsonDocument::fromJson(examples.next().captured(1).toUtf8()).object();
            QCOMPARE(params["name"].toString(), "preview_hmi");
            const auto args = params["arguments"].toObject();
            const auto report = f.get("preview_hmi", args);
            QVERIFY2(f.error.isEmpty(), qPrintable(f.error));
            types.insert(args["type"].toString());
            if (args["type"] == "components") {
                QCOMPARE(f.image.size(), QSize(1080, 640));
                QCOMPARE(report["tiles"].toArray().size(), 4);
            } else {
                QCOMPARE(report["validation"].toString(), "syntax_and_literal_bindings");
                QVERIFY(report["requires_trust"].toBool());
                QVERIFY(!report["bindings"].toArray().isEmpty());
                QVERIFY(f.image.isNull());
            }
        }
        QCOMPARE(types, (QSet<QString>{"components", "qml"}));
        QCOMPARE(f.revision(), revision);
    }

    void components() {
        Fixture f;
        QVERIFY2(f.start(), qPrintable(f.error));
        const auto points = f.call("list_registers").array();
        auto key = points.at(1)["key"].toString();
        QVERIFY(!key.isEmpty());
        const auto before = f.read("layout.json");
        const auto profile = f.read("Motor.psproj");
        auto rev = f.revision();
        A tiles{
            J{{"kind", "gauge"}, {"key", key}, {"maximum", 3000}, {"title", "电机转速"}, {"color", "green"}},
            J{{"kind", "value"}, {"register_id", f.point()["register_id"]}},
            J{{"kind", "qml"}, {"key", points.at(2)["key"]}, {"widget", "数字读数.qml"}},
            J{{"kind", "status"}, {"key", points.at(3)["key"]}, {"color", "green"}},
            J{{"kind", "timer"}, {"title", "测试计时"}, {"seconds", 60}, {"span", 2}},
            J{{"kind", "note"}, {"title", "实验记录"}, {"text", "压缩机运行状态 · 模拟采集"}, {"span", 2}}};
        J draft{{"type", "components"}, {"name", "监测页"}, {"tiles", tiles}};
        auto preview = f.get("preview_hmi", draft);
        QVERIFY2(f.error.isEmpty(), qPrintable(f.error));
        QCOMPARE(f.image.size(), QSize(1080, 640));
        QVERIFY(!preview.contains("png_base64"));
        // The custom QML tile must render its readout while the desktop is still on live data.
        int pixels = 0;
        for (int x = 565; x < 796; ++x)
            for (int y = 72; y < 170; ++y)
                pixels += f.image.pixelColor(x, y).lightness() > 100;
        QVERIFY(pixels > 40);
        QVERIFY2(preview["warnings"].toArray().isEmpty(),
                 qPrintable(QString::fromUtf8(QJsonDocument(preview).toJson())));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(f.image.save("hmi-mcp-components.png"));
        QCOMPARE(f.read("layout.json"), before);
        QCOMPARE(f.revision(), rev);
        draft["expected"] = rev;
        auto saved = f.get("create_hmi_page", draft);
        QVERIFY2(saved["saved"].toBool(), qPrintable(f.error));
        auto pageId = saved.value("page")["page_id"].toString();
        QVERIFY(!pageId.isEmpty());
        J pick{{"page_id", pageId}};
        auto get = f.get("get_hmi_page", pick);
        QCOMPARE(get["tiles"][1]["key"].toString(), points.at(0)["key"].toString());
        QCOMPARE(get["tiles"].toArray().size(), 6);
        QVERIFY(!f.read("HMI/监测页.json").isEmpty());
        QVERIFY(!f.read("HMI/widgets/数字读数.qml").isEmpty());
        QCOMPARE(f.read("Motor.psproj"), profile);
        QCOMPARE(f.w.running(), true);
        auto capture = pick;
        capture["width"] = 520;
        capture["height"] = 280;
        capture["scroll_y"] = 300;
        auto shot = f.get("capture_hmi", capture);
        QVERIFY2(f.error.isEmpty(), qPrintable(f.error));
        QCOMPARE(f.image.size(), QSize(520, 280));
        QVERIFY(shot["scroll_y"].toInt() > 0);
        J change{{"page_id", pageId}, {"expected", rev}, {"tiles", A{J{{"kind", "value"}, {"key", key}}}}};
        f.call("update_hmi_page", change);
        QVERIFY(f.error.contains("expected"));
        change["expected"] = get["expected"];
        auto board = f.w.findChild<Board *>();
        board->edit();
        f.call("update_hmi_page", change);
        QVERIFY(f.error.contains("正在编辑"));
        board->cancelEdit();
        auto updated = f.get("update_hmi_page", change);
        QVERIFY2(updated["saved"].toBool(), qPrintable(f.error));
        ProjectFiles stored;
        QVERIFY2(stored.read(f.file, f.error), qPrintable(f.error));
        QCOMPARE(stored.dashboard["pages"].toArray().last()["tiles"].toArray().size(), 1);
        QCOMPARE(f.get("get_hmi_page", pick)["expected"], updated["expected"]);
        f.w.go(1);
        QVERIFY(board->select(pageId.section(':', 1).toInt()));
        QTest::qWait(160);
        auto live = f.get("capture_hmi", pick);
        QVERIFY2(f.error.isEmpty(), qPrintable(f.error));
        QCOMPARE(live["image_source"].toString(), "visible");
        QVERIFY(!f.image.isNull());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(f.image.save("hmi-mcp-visible.png"));
    }

    void validation() {
        Fixture f;
        QVERIFY2(f.start(), qPrintable(f.error));
        const auto rev = f.revision();
        auto key = f.point()["key"].toString();
        for (const auto &tile :
             {J{{"kind", "gauge"}, {"key", key}, {"minimum", 120}, {"maximum", 4}},
              J{{"kind", "control"}, {"key", key}}, J{{"kind", "status"}, {"key", "missing"}},
              J{{"kind", "value"}, {"register_id", "0:" + key}},
              J{{"kind", "qml"}, {"key", key}, {"widget", "../missing.qml"}},
              J{{"kind", "timer"}, {"seconds", 0}}, J{{"kind", "bad"}},
              J{{"kind", "trend"}, {"key", key}, {"width", 4}}}) {
            f.call("create_hmi_page", {{"name", "失败页"}, {"type", "components"}, {"tiles", A{tile}}});
            QVERIFY2(!f.error.isEmpty(), qPrintable(QString::fromUtf8(QJsonDocument(tile).toJson())));
        }
        for (const auto source : {"import QtQuick\nItem {", "import QtQuick\nWindow {}",
                                  "import QtQuick\nItem { property var x1: probe.byKey[\"missing\"] }",
                                  "import QtQuick\nItem { property var x1: probe.byName[\"不存在\"] }",
                                  "import QtQuick\nItem { property var x1: probe.byAddress[12345] }"}) {
            f.call("create_hmi_page", {{"name", "失败页"}, {"type", "qml"}, {"source", source}});
            QVERIFY2(!f.error.isEmpty(), source);
        }
        QCOMPARE(f.revision(), rev);
        QVERIFY(f.read("HMI/失败页.json").isEmpty());
    }

    void qmlTrustAndReload() {
        Fixture f;
        QVERIFY2(f.start(), qPrintable(f.error));
        auto key = f.point()["key"].toString();
        auto source =
            QString(
                "import QtQuick\nRectangle { color: '#102635'; readonly property var p: probe.byKey['%1'];"
                "Text { anchors.centerIn: parent; color: '#7beccc'; font.pixelSize: 48; text: p.name+' "
                "'+p.display+' '+p.unit } }")
                .arg(key);
        auto panels = f.w.findChild<Panels *>();
        QSignalSpy writes(panels, &Panels::writeRequested);
        J draft{{"type", "qml"}, {"name", "电机面板"}, {"source", source}};
        auto preview = f.get("preview_hmi", draft);
        QVERIFY2(f.error.isEmpty(), qPrintable(f.error));
        QCOMPARE(preview["bindings"][0]["key"].toString(), key);
        QVERIFY(preview["requires_trust"].toBool());
        QVERIFY(f.image.isNull());
        auto saved = f.get("create_hmi_page", draft);
        QVERIFY2(saved["saved"].toBool(), qPrintable(f.error));
        QCOMPARE(f.read("HMI/qml/电机面板.qml"), source.toUtf8());
        const auto id = saved.value("page")["page_id"].toString();
        J pick{{"page_id", id}};
        f.call("capture_hmi", pick);
        QVERIFY(f.error.contains("信任"));
        QVERIFY(!panels->trusted(source));
        // Grant only this test fixture's exact QML via the normal desktop dialog.
        int approved = 0;
        QTimer review;
        QObject::connect(&review, &QTimer::timeout, &review, [&] {
            if (auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                if (box->detailedText() == source) {
                    ++approved;
                    box->button(QMessageBox::Yes)->click();
                } else
                    box->reject();
            }
        });
        review.start(10);
        f.w.go(1);
        QTest::qWait(100);
        if (!panels->loaded() || panels->current() != 3)
            panels->select(3);
        QTRY_VERIFY(panels->loaded());
        QCOMPARE(approved, 1);
        auto output = f.get("capture_hmi", {{"page_id", id}, {"width", 800}, {"height", 440}});
        QVERIFY2(f.error.isEmpty(), qPrintable(f.error));
        QCOMPARE(f.image.size(), QSize(800, 440));
        QCOMPARE(f.image.pixelColor(5, 5), QColor("#102635"));
        QVERIFY(output["warnings"].toArray().isEmpty());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(f.image.save("hmi-mcp-qml.png"));
        auto visible = f.get("capture_hmi", pick);
        QVERIFY2(f.error.isEmpty(), qPrintable(f.error));
        QCOMPARE(visible["image_source"].toString(), "visible");
        QCOMPARE(f.image.pixelColor(5, 5), QColor("#102635"));
        const auto original = f.get("get_hmi_page", pick);
        QCOMPARE(original["source"].toString(), source);
        const auto updatedSource = source.replace("#102635", "#263510");
        auto changed =
            f.get("update_hmi_page",
                  {{"page_id", id}, {"expected", original["expected"]}, {"source", updatedSource}});
        QVERIFY2(changed["requires_trust"].toBool(), qPrintable(f.error));
        QVERIFY(!panels->loaded());
        QCOMPARE(approved, 1);
        QVERIFY(!panels->trusted(updatedSource));
        QCOMPARE(f.read("HMI/qml/电机面板.qml"), updatedSource.toUtf8());
        QCOMPARE(writes.count(), 0);
        panels->select(3);
        QTRY_VERIFY(panels->loaded());
        QCOMPARE(approved, 2);
        QVERIFY(panels->trusted(updatedSource));
    }

    void roundTrip() {
        Fixture f;
        QVERIFY2(f.start(), qPrintable(f.error));
        const auto key = f.point()["key"].toString();
        J draft{{"name", "计时实验"},
                {"type", "components"},
                {"tiles", A{J{{"kind", "timer"}, {"seconds", 60}}, J{{"kind", "trend"}, {"key", key}}}}};
        auto saved = f.get("create_hmi_page", draft);
        QVERIFY2(saved["saved"].toBool(), qPrintable(f.error));
        const auto boardId = saved.value("page")["page_id"].toString();
        auto layout = f.get("get_hmi_page", {{"page_id", boardId}});
        auto tiles = layout["tiles"].toArray();
        const auto timer = tiles.at(0)["timerId"].toString();
        QVERIFY(!timer.isEmpty());
        tiles.append(tiles.takeAt(0));
        const auto change = f.get("update_hmi_page",
                                  {{"page_id", boardId}, {"tiles", tiles}, {"expected", layout["expected"]}});
        QVERIFY2(change["saved"].toBool(), qPrintable(f.error));
        const auto source = QString("import QtQuick\nItem { property var p: probe.byKey['%1'] }").arg(key);
        const auto full =
            f.get("create_hmi_page", {{"name", "独立页面"}, {"type", "qml"}, {"source", source}});
        QVERIFY2(full["saved"].toBool(), qPrintable(f.error));
        const auto pageId = full["page"]["page_id"].toString();
        f.w.setProjectRunning(f.id, false);
        f.projects->closeCurrent();
        QCOMPARE(f.w.deviceId(), 0);
        QVERIFY(f.w.openProject(f.file));
        f.id = f.w.deviceId();
        const auto board = f.get("get_hmi_page", {{"page_id", boardId}});
        QCOMPARE(board["tiles"][1]["timerId"].toString(), timer);
        QCOMPARE(board["tiles"][0]["key"].toString(), key);
        const auto page = f.get("get_hmi_page", {{"page_id", pageId}});
        QCOMPARE(page["source"].toString(), source);
        QVERIFY(!page["trusted"].toBool());
    }

    void inactiveAndConflict() {
        Fixture f;
        QVERIFY2(f.start(), qPrintable(f.error));
        auto key = f.point()["key"].toString();
        auto first = f.id;
        f.w.action("demo");
        const auto second = f.w.deviceId();
        QVERIFY(first != second);
        const auto other = f.tmp.filePath("Other/Other.psproj");
        QVERIFY(f.projects->saveFile(other));
        const auto display = f.w.findChild<Board *>()->projectData();
        const auto rev = f.revision();
        J draft{{"type", "components"},
                {"name", "后台工程页"},
                {"expected", rev},
                {"tiles", A{J{{"kind", "value"}, {"key", key}}}}};
        auto saved = f.get("create_hmi_page", draft);
        QVERIFY2(saved["saved"].toBool(), qPrintable(f.error));
        QCOMPARE(f.w.deviceId(), second);
        QCOMPARE(f.w.findChild<Board *>()->projectData(), display);
        QVERIFY(!f.read("HMI/后台工程页.json").isEmpty());
        auto qml = f.get("create_hmi_page",
                         {{"type", "qml"}, {"name", "左侧页"}, {"source", "import QtQuick\nItem {}"}});
        QVERIFY2(qml["saved"].toBool(), qPrintable(f.error));
        QCOMPARE(f.w.deviceId(), second);
        const auto revision = f.revision();
        QFile external(QFileInfo(f.file).dir().filePath("HMI/后台工程页.json"));
        QVERIFY(external.open(QFile::Append));
        external.write("  ");
        external.close();
        auto bytes = f.read("HMI/后台工程页.json");
        f.call("update_hmi_page",
               {{"page_id", saved.value("page")["page_id"]}, {"expected", revision}, {"name", "新名字"}});
        QVERIFY2(f.error.contains("外部"), qPrintable(f.error));
        QCOMPARE(f.read("HMI/后台工程页.json"), bytes);
        QCOMPARE(f.revision(), revision);
        QCOMPARE(f.w.deviceId(), second);
        QVERIFY(f.w.findChild<Panels *>()->availableFor(first));
        f.w.choose(first);
        QVERIFY(f.w.findChild<Board *>()->names().contains("后台工程页"));
        QVERIFY(f.w.findChild<Panels *>()->names().contains("左侧页"));
    }
};
QTEST_MAIN(HmiToolsTests)
#include "hmitools_tests.moc"
