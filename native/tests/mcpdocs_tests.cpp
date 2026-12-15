#include "gateway.h"
#include "mcpdocs.h"
#include <QtNetwork>
#include <QtTest>

using namespace ps;
using J = QJsonObject;
using A = QJsonArray;

namespace {
const QString base = "probestation://docs/";
QString firstText(const J &result) {
    return result["content"][0]["text"].toString();
}
const QRegularExpression jsonExample(R"(\x60{3}json\n([\s\S]*?)\n\x60{3})");
} // namespace

class McpDocsTests final : public QObject {
    Q_OBJECT
  private slots:
    void catalogue_data() {
        QTest::addColumn<bool>("local");
        QTest::addColumn<bool>("writable");
        QTest::newRow("loopback read") << true << false;
        QTest::newRow("loopback edit") << true << true;
        QTest::newRow("LAN read") << false << false;
        QTest::newRow("LAN edit") << false << true;
    }
    void catalogue() {
        QFETCH(bool, local);
        QFETCH(bool, writable);
        McpDocs docs(local, writable);
        const auto index = docs.read(base + "index");
        QVERIFY(index.contains(writable ? "允许修改" : "当前只读"));
        const auto tools = docs.tools();
        QVERIFY(tools.first()["annotations"]["readOnlyHint"].toBool());
        QCOMPARE(tools.first()["name"].toString(), "get_documentation");
        A expected{tools.first()};
        for (const QJsonValue def : Operations::tools(local))
            if (writable || !Operations::changes(def["name"].toString()))
                expected.append(def);
        QCOMPARE(tools, expected);

        J schemas;
        const auto listing = docs.read(base + "tools");
        for (const QJsonValue def : tools) {
            const auto name = def["name"].toString();
            const auto uri = base + "tools/" + name;
            QVERIFY(listing.contains("(" + uri + ")"));
            const auto reference = docs.read(uri);
            QCOMPARE(firstText(docs.call(J{{"topic", name}})), reference);
            const auto match = jsonExample.match(reference);
            QVERIFY2(match.hasMatch(), qPrintable(name));
            const auto schema = QJsonDocument::fromJson(match.captured(1).toUtf8()).object();
            QCOMPARE(schema, def["inputSchema"].toObject());
            schemas[name] = schema;
        }

        QSet<QString> topics{"index", "standards", "tips",    "readings", "history",
                             "hmi",   "qml",       "widgets", "tools"};
        if (writable)
            topics << "actions" << "configuration";
        if (local)
            topics << "debug";
        const auto resources = docs.resources();
        QCOMPARE(resources.size(), topics.size());
        for (const QJsonValue page : resources) {
            const auto id = page["name"].toString();
            const auto uri = page["uri"].toString();
            QVERIFY(topics.remove(id));
            QCOMPARE(page["mimeType"].toString(), "text/markdown");
            QCOMPARE(uri, base + id);
            QVERIFY(index.contains(uri));
            const auto markdown = docs.read(uri);
            QVERIFY2(markdown.startsWith("# "), qPrintable(id));
            QCOMPARE(firstText(docs.call(J{{"topic", id}})), markdown);
            QCOMPARE(firstText(docs.call(J{{"topic", uri}})), markdown);

            const QRegularExpression link(R"(\]\(([^)]+)\))");
            auto links = link.globalMatch(markdown);
            while (links.hasNext()) {
                const auto target = links.next().captured(1);
                QVERIFY2(!docs.read(target).isEmpty(), qPrintable(target));
            }
            // Keep every published example in sync with the tools exposed to this client.
            auto examples = jsonExample.globalMatch(markdown);
            while (examples.hasNext()) {
                auto json = examples.next().captured(1);
                const auto obj = QJsonDocument::fromJson(json.toUtf8()).object();
                const J params = obj.contains("params") ? obj["params"].toObject() : obj;
                const auto name = params["name"].toString();
                QVERIFY2(schemas.contains(name), qPrintable(json));
                const J schema = schemas.value(name).toObject();
                const auto args = params["arguments"].toObject();
                for (const QJsonValue key : schema["required"].toArray())
                    QVERIFY2(args.contains(key.toString()), qPrintable(json));
                const auto properties = schema["properties"].toObject();
                for (const auto &key : args.keys()) {
                    QVERIFY2(properties.contains(key), qPrintable(json));
                    const auto allowed = properties[key]["enum"].toArray();
                    QVERIFY2(allowed.isEmpty() || allowed.contains(args[key]), qPrintable(json));
                }
            }
        }
        QVERIFY(topics.isEmpty());
        QCOMPARE(docs.read(base + "hmi").contains("create_hmi_page"), writable);
        QCOMPARE(docs.read(base + "qml").contains("probe.byKey"), true);
        QVERIFY(docs.read(base + "widgets").contains("tileData"));
        for (const auto &id : QStringList{"configuration", "actions", "create_hmi_page", "write_register",
                                          "debug", "get_debug_snapshot"}) {
            const bool visible = id.contains("debug") ? local : writable;
            const auto uri = base + (id.contains('_') ? "tools/" : "") + id;
            QCOMPARE(!docs.read(uri).isEmpty(), visible);
            QCOMPARE(docs.call(J{{"topic", id}}).value("isError").toBool(), !visible);
            QCOMPARE((index + listing).contains(uri + ")"), visible);
        }
    }
    void onlyDocumentUris() {
        McpDocs docs(true, true);
        for (const auto &uri :
             QStringList{"file:///C:/test.txt", ":/agent/docs/agent/tips.md", base, base + "unknown",
                         base + "../tips", base + "%2e%2e/tips", base + "tools/", base + "tools/../index",
                         base + "tools/rest.get_history", base + "tips?token=example"}) {
            QVERIFY(docs.read(uri).isEmpty());
            QVERIFY(docs.call(J{{"topic", uri}}).value("isError").toBool());
        }
        for (const QJsonValue invalid : A{J{{"topic", 1}}, J{{"topic", ""}},
                                          J{{"topic", "tips"}, {"extra", 1}}, "tips", A{}, QJsonValue::Null})
            QVERIFY(docs.call(invalid).value("isError").toBool());
    }

    void httpDiscoveryAndFallback() {
        int dispatches = 0;
        Gateway gateway(nullptr, [&](QString name, J, Reply reply) {
            ++dispatches;
            reply(J{{"tool", name}}, {});
        });
        QString error;
        QVERIFY2(gateway.start(false, 0, 0, false, error), qPrintable(error));
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy::NoProxy);
        int status = 0;
        auto rpc = [&](QString method, J params = {}, bool browser = false) {
            QNetworkRequest request{QUrl("http://127.0.0.1:" + QString::number(gateway.port(true)) + "/mcp")};
            request.setTransferTimeout(4000);
            request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            if (browser)
                request.setRawHeader("Origin", "https://example.invalid");
            const J obj{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", params}};
            auto reply = network.post(request, QJsonDocument(obj).toJson());
            QEventLoop loop;
            connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto result = QJsonDocument::fromJson(reply->readAll()).object();
            reply->deleteLater();
            return result;
        };
        rpc("resources/list", {}, true);
        QCOMPARE(status, 403);
        rpc("tools/call", {{"name", "get_documentation"}}, true);
        QCOMPARE(status, 403);
        const auto init = rpc("initialize", {{"protocolVersion", "2025-11-25"}}).value("result");
        QCOMPARE(status, 200);
        QVERIFY(init["capabilities"]["resources"].isObject());
        QVERIFY(init["capabilities"]["tools"].isObject());
        const auto instructions = init["instructions"].toString();
        for (const auto &keyword : QStringList{"get_documentation", "standards", "tips", base + "index"})
            QVERIFY(instructions.contains(keyword));

        const McpDocs docs(true, false);
        QCOMPARE(rpc("resources/list").value("result")["resources"].toArray(), docs.resources());
        const auto templates = rpc("resources/templates/list").value("result")["resourceTemplates"];
        QCOMPARE(templates[0]["uriTemplate"].toString(), base + "tools/{name}");
        QCOMPARE(rpc("tools/list").value("result")["tools"].toArray(), docs.tools());
        const auto guide = rpc("tools/call", {{"name", "get_documentation"}}).value("result");
        QCOMPARE(firstText(guide.toObject()), docs.read(base + "index"));
        for (const QString &topic : QStringList{"standards", "tips", "preview_hmi"}) {
            const auto uri = base + (topic == "preview_hmi" ? "tools/" : "") + topic;
            const auto page = rpc("resources/read", {{"uri", uri}}).value("result")["contents"][0];
            QCOMPARE(page["uri"].toString(), uri);
            QCOMPARE(page["mimeType"].toString(), "text/markdown");
            const auto tool =
                rpc("tools/call", {{"name", "get_documentation"}, {"arguments", J{{"topic", topic}}}})
                    .value("result");
            QVERIFY(!tool["isError"].toBool(true));
            QCOMPARE(firstText(tool.toObject()), page["text"].toString());
            if (topic == "preview_hmi")
                QVERIFY(page["text"].toString().contains("scroll_y"));
        }
        QCOMPARE(rpc("resources/read").value("error")["code"].toInt(), -32602);
        QCOMPARE(rpc("resources/read", {{"uri", base + "actions"}}).value("error")["code"].toInt(), -32002);
        const auto hidden = rpc(
            "tools/call", {{"name", "get_documentation"}, {"arguments", J{{"topic", "update_hmi_page"}}}});
        QVERIFY(hidden["result"]["isError"].toBool());
        QCOMPARE(dispatches, 0);
        const auto normal = rpc("tools/call", {{"name", "list_devices"}});
        QCOMPARE(dispatches, 1);
        QVERIFY(firstText(normal["result"].toObject()).contains("list_devices"));
    }
};
QTEST_MAIN(McpDocsTests)
#include "mcpdocs_tests.moc"
