#include "window.h"
#include <QWebSocket>
#include <QtNetwork>
#include <QtTest>
#include <QtWidgets>
#ifdef Q_OS_WIN
#include <windows.h>
#include <dpapi.h>
#endif

using namespace ps;
using J = QJsonObject;

namespace {
QToolButton *statusButton(Window &window) {
    for (auto button : window.findChildren<QToolButton *>())
        if (button->text().startsWith("REST") && button->text().contains("MCP"))
            return button;
    return nullptr;
}

struct Form {
    QCheckBox *enabled, *lan, *writable;
    QSpinBox *rest, *mcp;
};

void settings(Window &window, const std::function<void(Form)> &edit, bool accept = true,
              bool expectError = false) {
    auto button = statusButton(window);
    QVERIFY(button);
    bool opened = false;
    QTimer::singleShot(0, &window, [&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        auto cleanup = qScopeGuard([dialog] {
            if (dialog->isVisible())
                dialog->reject();
        });
        auto buttons = dialog->findChild<QDialogButtonBox *>();
        Form form{dialog->findChild<QCheckBox *>("servicesEnabled"),
                  dialog->findChild<QCheckBox *>("serviceLan"),
                  dialog->findChild<QCheckBox *>("serviceWritable"),
                  dialog->findChild<QSpinBox *>("restPort"), dialog->findChild<QSpinBox *>("mcpPort")};
        QVERIFY(!dialog->findChild<QLineEdit *>("serviceToken"));
        QVERIFY(buttons && form.enabled && form.lan && form.writable && form.rest && form.mcp);
        opened = true;
        edit(form);
        buttons->button(accept ? QDialogButtonBox::Ok : QDialogButtonBox::Cancel)->click();
        QCOMPARE(dialog->isVisible(), expectError);
        if (expectError)
            QVERIFY(!dialog->findChild<QLabel *>("serviceMessage")->text().isEmpty());
    });
    button->click();
    QVERIFY(opened);
}

struct Services {
    int rest = 0, mcp = 0;
    QJsonDocument data;

    bool reserve() {
        QTcpServer a, b;
        if (!a.listen(QHostAddress::LocalHost, 0) || !b.listen(QHostAddress::LocalHost, 0))
            return false;
        rest = a.serverPort();
        mcp = b.serverPort();
        return true;
    }

    void enable(Window &window, bool writable = false) {
        settings(window, [&](Form form) {
            QVERIFY(!form.enabled->isChecked());
            QVERIFY(!form.lan->isChecked() && !form.writable->isChecked());
            form.enabled->setChecked(true);
            form.rest->setValue(rest);
            form.mcp->setValue(mcp);
            form.writable->setChecked(writable);
        });
        QVERIFY(statusButton(window)->text().contains(QString::number(rest)));
    }

    int request(QString path, J params = {}, bool crossSite = false) {
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy::NoProxy);
        QNetworkRequest r{QUrl("http://127.0.0.1:" + QString::number(path == "/mcp" ? mcp : rest) + path)};
        r.setTransferTimeout(3000);
        r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        if (crossSite)
            r.setRawHeader("Sec-Fetch-Site", "cross-site");
        auto reply = params.isEmpty() ? network.get(r) : network.post(r, QJsonDocument(params).toJson());
        QEventLoop loop;
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        data = QJsonDocument::fromJson(reply->readAll());
        return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    }

    void verify(bool writable) {
        QCOMPARE(request("/api/services", {}, true), 403);
        QCOMPARE(request("/api/services"), 200);
        const auto status = data.object();
        QCOMPARE(status["rest_port"].toInt(), rest);
        QCOMPARE(status["mcp_port"].toInt(), mcp);
        QCOMPARE(status["writable"].toBool(!writable), writable);
        QCOMPARE(status["lan"].toBool(true), false);
        QVERIFY(!status.contains("token"));
        const J list{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}};
        QCOMPARE(request("/mcp", list, true), 403);
        QCOMPARE(request("/mcp", list), 200);
        QVERIFY(data.toJson().contains("list_devices"));
        QCOMPARE(data.toJson().contains("write_register"), writable);
    }
};
} // namespace

class ServicesTests : public QObject {
    Q_OBJECT
  private slots:
    void startupAndShutdown() {
        // Reopen the same isolated data directory in a fresh Qt process with no cached settings.
        const auto restartRoot = qEnvironmentVariable("PS_TEST_SERVICE_RESTART");
        if (!restartRoot.isEmpty()) {
            Window w(restartRoot);
            QString error;
            QVERIFY2(w.initialize(error), qPrintable(error));
            Services recovered;
            settings(
                w,
                [&](Form form) {
                    QVERIFY(form.enabled->isChecked());
                    recovered.rest = form.rest->value();
                    recovered.mcp = form.mcp->value();
                },
                false);
            QVERIFY(recovered.rest && recovered.mcp);
            recovered.verify(false);
            return;
        }
        QTemporaryDir dir;
        Services api;
        QVERIFY(dir.isValid() && api.reserve());
        QString error;
        {
            QSettings old(dir.filePath("layout.ini"), QSettings::IniFormat);
            old.setValue("api/port", api.rest);
            old.setValue("api/mcp", api.mcp);
            old.sync();
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            QVERIFY(statusButton(w) && statusButton(w)->text().contains("关闭"));
            settings(
                w,
                [&](Form form) {
                    QCOMPARE(form.rest->value(), api.rest);
                    QCOMPARE(form.mcp->value(), api.mcp);
                    form.enabled->setChecked(true);
                },
                false);
            QVERIFY(statusButton(w)->text().contains("关闭"));
            api.enable(w);
            api.verify(false);
            QFile saved(dir.filePath("api-services.dat"));
            QVERIFY(saved.open(QIODevice::ReadOnly) && saved.size() > 0);
        }
        QProcess restart;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("PS_TEST_SERVICE_RESTART", dir.path());
        restart.setProcessEnvironment(env);
        restart.setProcessChannelMode(QProcess::MergedChannels);
        restart.start(QCoreApplication::applicationFilePath(),
                      {"startupAndShutdown", "-platform", "offscreen"});
        QVERIFY2(restart.waitForFinished(30000), qPrintable(restart.errorString()));
        QVERIFY2(restart.exitStatus() == QProcess::NormalExit && restart.exitCode() == 0,
                 restart.readAll().constData());
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            api.verify(false);
            QWebSocket ws;
            QNetworkRequest r{QUrl("ws://127.0.0.1:" + QString::number(api.rest) + "/ws")};
            QWebSocket foreign("https://example.invalid");
            QSignalSpy denied(&foreign, &QWebSocket::errorOccurred);
            foreign.open(r);
            QTRY_VERIFY(!denied.isEmpty());
            QVERIFY(!foreign.isValid());
            ws.open(r);
            QTRY_VERIFY(ws.isValid());
            settings(w, [&](Form form) { QVERIFY(form.enabled->isChecked()); });
            QCOMPARE(api.request("/api/services"), 200);
            QCOMPARE(api.data.object().value("websockets").toInt(), 1);
            settings(w, [](Form form) { form.enabled->setChecked(false); });
            QTRY_COMPARE(ws.state(), QAbstractSocket::UnconnectedState);
            QVERIFY(statusButton(w)->text().contains("关闭"));
        }
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            QVERIFY(statusButton(w)->text().contains("关闭"));
            QTcpServer a, b;
            QVERIFY(a.listen(QHostAddress::LocalHost, api.rest));
            QVERIFY(b.listen(QHostAddress::LocalHost, api.mcp));
        }
    }
    void upgradeKeepsPortsAndDropsOldCredentials() {
        QTemporaryDir dir;
        Services api;
        QVERIFY(dir.isValid() && api.reserve());
        J old{{"enabled", true}, {"rest", api.rest}, {"mcp", api.mcp},
              {"lan", true},     {"writable", true}, {"token", "previous-test-value"}};
        QByteArray data = QJsonDocument(old).toJson(QJsonDocument::Compact);
#ifdef Q_OS_WIN
        DATA_BLOB plain{static_cast<DWORD>(data.size()), reinterpret_cast<BYTE *>(data.data())}, stored{};
        QVERIFY(CryptProtectData(&plain, L"ProbeStation API", nullptr, nullptr, nullptr,
                                 CRYPTPROTECT_UI_FORBIDDEN, &stored));
        data = QByteArray(reinterpret_cast<char *>(stored.pbData), stored.cbData);
        LocalFree(stored.pbData);
#endif
        QFile file(dir.filePath("api-services.dat"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), data.size());
        file.close();
        QString error;
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        api.verify(false);
        settings(
            w,
            [](Form form) {
                QVERIFY(form.enabled->isChecked());
                QVERIFY(!form.lan->isChecked() && !form.writable->isChecked());
            },
            false);
        QVERIFY(file.open(QIODevice::ReadOnly));
        data = file.readAll();
#ifdef Q_OS_WIN
        DATA_BLOB encoded{static_cast<DWORD>(data.size()), reinterpret_cast<BYTE *>(data.data())}, decoded{};
        QVERIFY(CryptUnprotectData(&encoded, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                   &decoded));
        data = QByteArray(reinterpret_cast<char *>(decoded.pbData), decoded.cbData);
        LocalFree(decoded.pbData);
#endif
        const auto saved = QJsonDocument::fromJson(data).object();
        QCOMPARE(saved["version"].toInt(), 2);
        QVERIFY(!saved.contains("token"));
        QVERIFY(!saved["writable"].toBool(true));
        QVERIFY(!saved["lan"].toBool(true));
    }

    void busyPortRecovers() {
        QTemporaryDir dir;
        Services api;
        QVERIFY(dir.isValid() && api.reserve());
        QString error;
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            api.enable(w, true);
            QTcpServer blocker;
            QVERIFY(blocker.listen(QHostAddress::LocalHost, 0));
            settings(w, [&](Form form) { form.mcp->setValue(blocker.serverPort()); }, true, true);
            api.verify(true);
        }
        QTcpServer busy;
        QVERIFY(busy.listen(QHostAddress::LocalHost, api.mcp));
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        QVERIFY(statusButton(w)->text().contains("等待重试"));
        QVERIFY(statusButton(w)->toolTip().contains(QString::number(api.mcp)));
        settings(w, [](Form form) { QVERIFY(form.enabled->isChecked()); }, false);
        busy.close();
        QTRY_VERIFY_WITH_TIMEOUT(statusButton(w)->text().contains(QString::number(api.mcp)), 9000);
        api.verify(true);
    }
    void explicitRestChangesPersist() {
        QTemporaryDir dir;
        Services api, next;
        QVERIFY(dir.isValid() && api.reserve());
        QString error;
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            api.enable(w, true);
            QVERIFY(next.reserve());
            QCOMPARE(api.request("/api/services/restart",
                                 {{"confirm", true}, {"rest_port", next.rest}, {"mcp_port", next.mcp}}),
                     200);
            QTRY_VERIFY(statusButton(w)->text().contains(QString::number(next.mcp)));
            next.verify(true);
        }
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            next.verify(true);
            QCOMPARE(next.request("/api/services/stop", {{"confirm", true}}), 200);
            QTRY_VERIFY(statusButton(w)->text().contains("关闭"));
        }
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            QVERIFY(statusButton(w)->text().contains("关闭"));
            settings(
                w,
                [&](Form form) {
                    QVERIFY(!form.enabled->isChecked());
                    QCOMPARE(form.mcp->value(), next.mcp);
                },
                false);
        }
    }
    void unreadableSettingsStayOffline() {
        QTemporaryDir dir;
        QFile file(dir.filePath("api-services.dat"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray invalid("invalid");
        QCOMPARE(file.write(invalid), invalid.size());
        file.close();
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        QVERIFY(statusButton(w)->text().contains("设置异常"));
        settings(w, [](Form form) { QVERIFY(!form.enabled->isChecked()); }, false);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), invalid);
    }
};
QTEST_MAIN(ServicesTests)
#include "services_tests.moc"
