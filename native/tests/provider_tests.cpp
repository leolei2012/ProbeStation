#include "provider.h"
#include "assistant.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>

using namespace ps;
using namespace ps::provider;
using Obj = QJsonObject;
using Arr = QJsonArray;
class ProviderTests : public QObject {
    Q_OBJECT
  private slots:
    void directory() {
        QCOMPARE(catalog().size(), 17);
        QSet<QString> protocolsUsed;
        for (QJsonValue preset : catalog())
            for (QJsonValue model : preset["models"].toArray()) {
                Obj config{{"id", "a"}, {"provider", preset["id"]}, {"model", model["id"]}};
                QCOMPARE(validate(config), QString());
                QCOMPARE(config.value("protocol"), model["protocol"]);
                QVERIFY(config.value("url").toString().startsWith("https://"));
                protocolsUsed.insert(config.value("protocol").toString());
            }
        QCOMPARE(protocolsUsed.size(), 5);
    }
    void messages() {
        Arr input{Obj{{"role", "user"},
                      {"content", Arr{Obj{{"type", "text"}, {"text", "question"}},
                                      Obj{{"type", "image_url"},
                                          {"image_url", Obj{{"url", "data:image/png;base64,WA=="}}}}}}}};
        Arr tools{Obj{{"type", "function"},
                      {"function", Obj{{"name", "lookup"}, {"parameters", Obj{{"type", "object"}}}}}}};
        Obj profile{{"id", "abc"},
                    {"model", "fixture"},
                    {"url", "https://example.org/v1beta"},
                    {"stream", true},
                    {"effort", "low"}};
        for (auto protocol : protocols()) {
            profile["protocol"] = protocol;
            QCOMPARE(validate(profile), QString());
            auto packet = encode(profile, "secret123", input, tools);
            const auto body = packet.body;
            QVERIFY(!QJsonDocument(body).toJson().contains("secret123"));
            QVERIFY(!packet.request.url().toString().contains("secret123"));
            if (protocol == "google-generative-ai") {
                QCOMPARE(packet.request.rawHeader("x-goog-api-key"), "secret123");
                QCOMPARE(body["contents"][0]["parts"][1]["inlineData"]["data"].toString(), "WA==");
                QCOMPARE(body["tools"][0]["functionDeclarations"][0]["name"].toString(), "lookup");
                QVERIFY(packet.request.url().path().endsWith(":streamGenerateContent"));
            } else if (protocol == "anthropic-messages") {
                QCOMPARE(packet.request.rawHeader("x-api-key"), "secret123");
                QCOMPARE(body["messages"][0]["content"][1]["source"]["media_type"].toString(), "image/png");
                QCOMPARE(body["tools"][0]["input_schema"]["type"].toString(), "object");
            } else if (protocol == "openai-responses") {
                QCOMPARE(body["tools"][0]["name"].toString(), "lookup");
                QCOMPARE(body["input"][0]["content"][1]["type"].toString(), "input_image");
                QCOMPARE(body["reasoning"]["effort"].toString(), "low");
            } else {
                QCOMPARE(packet.request.rawHeader("Authorization"), "Bearer secret123");
                QCOMPARE(body["messages"], QJsonValue(input));
            }
        }
    }
    void streams_data() {
        QTest::addColumn<QString>("protocol");
        QTest::addColumn<QByteArray>("wire");
        QTest::newRow("chat")
            << QString("openai-completions")
            << QByteArray("data: "
                          "{\"choices\":[{\"delta\":{\"content\":\"好\",\"tool_calls\":[{\"index\":0,\"id\":"
                          "\"a\",\"function\":{\"name\":\"read\",\"arguments\":\"{\\\"x\\\":\"}}]}}]}\n"
                          "\n"
                          "data: "
                          "{\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{"
                          "\"arguments\":\"1}\"}}]}}]}\n"
                          "\n"
                          "data: [DONE]\n"
                          "\n");
        QTest::newRow("responses")
            << QString("openai-responses")
            << QByteArray("data: {\"type\":\"response.output_text.delta\",\"delta\":\"好\"}\n"
                          "\n"
                          "data: "
                          "{\"type\":\"response.completed\",\"response\":{\"output\":[{\"type\":\"function_"
                          "call\",\"call_id\":\"a\",\"name\":\"read\",\"arguments\":\"{\\\"x\\\":1}\"}]}}\n"
                          "\n");
        QTest::newRow("claude") << QString("anthropic-messages")
                                << QByteArray(
                                       "event: content_block_start\n"
                                       "data: "
                                       "{\"type\":\"content_block_start\",\"index\":0,\"content_block\":{"
                                       "\"type\":\"text\",\"text\":\"\"}}\n"
                                       "\n"
                                       "data: "
                                       "{\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":"
                                       "\"text_delta\",\"text\":\"好\"}}\n"
                                       "\n"
                                       "data: "
                                       "{\"type\":\"content_block_start\",\"index\":1,\"content_block\":{"
                                       "\"type\":\"tool_use\",\"id\":\"a\",\"name\":\"read\",\"input\":{}}}\n"
                                       "\n"
                                       "data: "
                                       "{\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":"
                                       "\"input_json_delta\",\"partial_json\":\"{\\\"x\\\":1}\"}}\n"
                                       "\n"
                                       "data: {\"type\":\"message_stop\"}\n"
                                       "\n");
        QTest::newRow("google") << QString("google-generative-ai")
                                << QByteArray("data: "
                                              "{\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"好\"},{"
                                              "\"functionCall\":{\"name\":\"read\",\"args\":{\"x\":1}},"
                                              "\"thoughtSignature\":\"sig\"}]},\"finishReason\":\"STOP\"}]}\n"
                                              "\n");
    }
    void streams() {
        QFETCH(QString, protocol);
        QFETCH(QByteArray, wire);
        Decoder decoder(protocol);
        for (auto c : wire)
            decoder.feed(QByteArray(1, c));
        auto result = decoder.finish();
        QVERIFY2(decoder.error.isEmpty(), qPrintable(decoder.error));
        QCOMPARE(decoder.text, QString("好"));
        auto call = result.value("tool_calls")[0];
        QCOMPARE(call["function"]["name"].toString(), "read");
        QCOMPARE(call["function"]["arguments"].toString(), "{\"x\":1}");
        Arr rows{result, Obj{{"role", "tool"}, {"tool_call_id", call["id"]}, {"content", "tool-result"}}};
        auto encoded = QJsonDocument(encode({{"protocol", protocol}}, {}, rows, {}).body).toJson();
        QVERIFY(encoded.contains("tool-result"));
        QVERIFY(encoded.contains("read"));
        QVERIFY(!encoded.contains("_parts"));
        if (protocol == "google-generative-ai")
            QVERIFY(encoded.contains("thoughtSignature"));
    }
    void nonStreaming_data() {
        QTest::addColumn<QString>("protocol");
        QTest::addColumn<QByteArray>("wire");
        QTest::newRow("responses")
            << QString("openai-responses")
            << QByteArray("{\"status\":\"completed\",\"error\":null,\"output\":[{\"type\":\"message\","
                          "\"content\":[{\"type\":\"output_text\",\"text\":\"ok\"}]}]}");
        QTest::newRow("claude") << QString("anthropic-messages")
                                << QByteArray("{\"content\":[{\"type\":\"thinking\",\"thinking\":\"hidden\"},"
                                              "{\"type\":\"text\",\"text\":\"ok\"}]}");
        QTest::newRow("gemini") << QString("google-generative-ai")
                                << QByteArray("{\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"ok\"}]},"
                                              "\"finishReason\":\"STOP\"}]}");
        QTest::newRow("mistral")
            << QString("mistral-conversations")
            << QByteArray(
                   "{\"choices\":[{\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"ok\"}]}}]}");
        QTest::newRow("chat")
            << QString("openai-completions")
            << QByteArray(
                   "{\"choices\":[{\"message\":{\"reasoning_content\":\"hidden\",\"content\":\"ok\"}}]}");
    }
    void nonStreaming() {
        QFETCH(QString, protocol);
        QFETCH(QByteArray, wire);
        Decoder decoder(protocol);
        decoder.feed(wire);
        const auto result = decoder.finish();
        QVERIFY2(decoder.error.isEmpty(), qPrintable(decoder.error));
        QCOMPARE(result["content"].toString(), QString("ok"));
        QVERIFY(!QJsonDocument(result).toJson().contains("hidden"));
    }
    void partial() {
        Decoder d("openai-completions");
        d.feed("data: {\"choices\":[{\"delta\":{\"content\":\"ok\"}}]}\r\n\r\n");
        QCOMPARE(d.text, "ok");
        QVERIFY(d.finish().isEmpty());
        QVERIFY(!d.error.isEmpty());
    }
    void discoveryAndAsk() {
        QTemporaryDir dir;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        Assistant panel(dir.filePath("settings.ini"), [] { return QString(); });
        QList<QByteArray> requests;
        connect(&server, &QTcpServer::newConnection, &panel, [&] {
            auto socket = server.nextPendingConnection();
            connect(
                socket, &QTcpSocket::readyRead, &panel, [socket, &requests, wire = QByteArray{}]() mutable {
                    wire += socket->readAll();
                    auto split = wire.indexOf("\r\n\r\n");
                    if (split < 0)
                        return;
                    bool list = wire.startsWith("GET ");
                    if (!list && !QJsonDocument::fromJson(wire.mid(split + 4)).isObject())
                        return;
                    requests.append(wire);
                    QByteArray response =
                        list
                            ? "{\"data\":[{\"id\":\"alpha\"}]}"
                            : "data: {\"choices\":[{\"delta\":{\"content\":\"hello\"}}]}\n\ndata: [DONE]\n\n";
                    socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                                  QByteArray::number(response.size()) + "\r\n\r\n" + response);
                    socket->disconnectFromHost();
                });
        });
        QJsonValue result;
        QString error;
        auto done = [&](QJsonValue v, QString e) {
            result = v;
            error = e;
        };
        auto url = QString("http://127.0.0.1:%1/v1/chat/completions").arg(server.serverPort());
        panel.service("save_provider",
                      {{"id", "fixture"}, {"url", url}, {"model", "alpha"}, {"apiKey", "mock-secret"}}, done);
        QVERIFY(error.isEmpty());
        panel.service("discover_models", {{"url", "https://example.org"}}, done);
        QTRY_VERIFY(result.isArray() || !error.isEmpty());
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(result[0]["id"].toString(), QString("alpha"));
        QCOMPARE(requests.size(), 1);
        QVERIFY(requests.first().startsWith("GET /v1/models "));
        QVERIFY(requests.first().toLower().contains("authorization: bearer mock-secret"));
        panel.ask("question", done);
        QTRY_VERIFY(result.isObject() || !error.isEmpty());
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(result["answer"].toString(), QString("hello"));
        QCOMPARE(requests.size(), 2);
        QVERIFY(requests.last().contains("question"));
        QVERIFY(!requests.last().contains("\"tools\""));
    }
    void profiles() {
        QTemporaryDir dir;
        auto path = dir.filePath("settings.ini");
        Assistant panel(path, [] { return QString(); });
        QJsonValue result;
        QString error;
        auto done = [&](QJsonValue v, QString e) {
            result = v;
            error = e;
        };
        Obj p{{"id", "test"},
              {"model", "fixture"},
              {"url", "https://example.org/v1/chat/completions"},
              {"apiKey", "abcdef123"}};
        panel.service("save_provider", p, done);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(result["hasKey"].toBool());
        QVERIFY(result["apiKey"].isUndefined());
        QFile ini(path);
        QVERIFY(ini.open(QIODevice::ReadOnly));
        QVERIFY(!ini.readAll().contains("abcdef123"));
        ini.close();
        p.remove("apiKey");
        p["url"] = "http://example.org";
        panel.service("save_provider", p, done);
        QVERIFY(!error.isEmpty());
        p["url"] = "https://example.net";
        panel.service("save_provider", p, done);
        QVERIFY(!result["hasKey"].toBool());
        panel.service("delete_provider", {{"id", "test"}}, done);
        QVERIFY(error.isEmpty());
        panel.service("get_settings", {}, done);
        QVERIFY(result["model"].isUndefined());
    }
};
QTEST_MAIN(ProviderTests)
#include "provider_tests.moc"
