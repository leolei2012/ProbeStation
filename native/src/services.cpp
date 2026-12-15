#include "operations.h"
#include "gateway.h"
#include "window.h"
#include <QtWidgets>
#ifdef Q_OS_WIN
#include <windows.h>
#include <dpapi.h>
#endif

namespace ps {
namespace {
const QString settingsFile = QStringLiteral("/api-services.dat");
#ifdef Q_OS_WIN
// Keep the saved access policy scoped to the signed-in Windows user.
QByteArray protect(QByteArray data, bool encrypt) {
    DATA_BLOB input{static_cast<DWORD>(data.size()), reinterpret_cast<BYTE *>(data.data())}, output{};
    const BOOL ok = encrypt ? CryptProtectData(&input, L"ProbeStation API", nullptr, nullptr, nullptr,
                                               CRYPTPROTECT_UI_FORBIDDEN, &output)
                            : CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                                                 CRYPTPROTECT_UI_FORBIDDEN, &output);
    if (!ok)
        return {};
    QByteArray result(reinterpret_cast<const char *>(output.pbData), output.cbData);
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    return result;
}
#endif
} // namespace

QString Operations::ServiceSettings::validate() const {
    if (restPort < 1 || restPort > 65535 || mcpPort < 1 || mcpPort > 65535 || restPort == mcpPort)
        return "两个服务端口必须在 1 到 65535 之间，且不能相同";
    return {};
}

QString Operations::ServiceSettings::load(const QString &root, bool &resetAccess) {
    resetAccess = false;
    QFile file(root + settingsFile);
    if (!file.exists()) {
        // Older installations remembered only the ports. Ports alone never grant access.
        QSettings layout(root + "/layout.ini", QSettings::IniFormat);
        restPort = layout.value("api/port", restPort).toInt();
        mcpPort = layout.value("api/mcp", mcpPort).toInt();
        return {};
    }
    if (!file.open(QIODevice::ReadOnly))
        return "无法读取服务设置 · " + file.errorString();
    auto data = file.readAll();
    file.close();
#ifdef Q_OS_WIN
    data = protect(std::move(data), false);
#endif
    const auto json = QJsonDocument::fromJson(data).object();
    const bool legacy = !json.contains("version") && json["token"].isString();
    if ((!legacy && json["version"].toInt() != 2) || !json["enabled"].isBool() || !json["lan"].isBool() ||
        !json["writable"].isBool())
        return "无法读取服务设置，请核对后重新启用";
    ServiceSettings saved{json["enabled"].toBool(), json["lan"].toBool(), json["writable"].toBool(),
                          json["rest"].toInt(), json["mcp"].toInt()};
    if (const auto error = saved.validate(); !error.isEmpty())
        return error;
    if (legacy) {
        // Permissions previously granted to credentialed clients need a new opt-in.
        const bool hadAccess = saved.lan || saved.writable;
        saved.lan = saved.writable = false;
        if (const auto error = saved.save(root); !error.isEmpty())
            return error;
        resetAccess = hadAccess;
    }
    *this = saved;
    return {};
}

QString Operations::ServiceSettings::save(const QString &root) const {
    const QJsonObject json{{"version", 2},         {"enabled", enabled}, {"lan", lan},
                           {"writable", writable}, {"rest", restPort},   {"mcp", mcpPort}};
    auto data = QJsonDocument(json).toJson(QJsonDocument::Compact);
#ifdef Q_OS_WIN
    data = protect(std::move(data), true);
    if (data.isEmpty())
        return "无法加密服务设置，原设置已保留";
#endif
    QSaveFile file(root + settingsFile);
    if (!file.open(QIODevice::WriteOnly))
        return "无法保存服务设置 · " + file.errorString();
#ifndef Q_OS_WIN
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        return "无法限制服务设置文件的访问权限";
#endif
    if (file.write(data) != data.size() || !file.commit())
        return "无法保存服务设置 · " + file.errorString();
    return {};
}

void Operations::restoreServices() {
    serviceRetry.setSingleShot(true);
    serviceRetry.setInterval(5000);
    connect(&serviceRetry, &QTimer::timeout, this, &Operations::refreshServices);
    bool resetAccess = false;
    serviceError = services.load(w->root, resetAccess);
    if (resetAccess)
        w->notify("服务现已免令牌访问，已切换为本机只读。可在 API 和 MCP 服务设置中重新开启局域网或写权限。");
    refreshServices();
}

bool Operations::listen(const ServiceSettings &settings, QString &error) {
    auto server =
        new Gateway(this, [this](QString name, QJsonObject args, Reply reply) { call(name, args, reply); });
    if (!server->start(settings.lan, settings.restPort, settings.mcpPort, settings.writable, error)) {
        server->deleteLater();
        return false;
    }
    gateway = server;
    return true;
}

void Operations::disconnectServices() {
    serviceRetry.stop();
    if (gateway) {
        gateway->stop();
        gateway->deleteLater();
        gateway = nullptr;
    }
}

void Operations::refreshServices() {
    if (w->closing)
        return;
    auto button = w->networkStatus;
    if (services.enabled && !gateway) {
        QString error;
        if (!listen(services, error)) {
            button->setText("REST · MCP  等待重试");
            button->setToolTip(error + "\n每 5 秒重试，点击修改设置");
            if (error != serviceError)
                w->notify(error + "，将自动重试");
            serviceError = error;
            serviceRetry.start();
            return;
        }
        serviceError.clear();
    }
    button->setToolTip(serviceError.isEmpty() ? "配置 REST、WebSocket 和 MCP 服务" : serviceError);
    if (gateway)
        button->setText(QString("REST %1   MCP %2%3")
                            .arg(services.restPort)
                            .arg(services.mcpPort)
                            .arg(services.writable ? " · 可写" : ""));
    else
        button->setText(serviceError.isEmpty() ? "REST · MCP  关闭" : "REST · MCP  设置异常");
}

QString Operations::applyServices(const ServiceSettings &next, bool restart) {
    if (const auto error = next.validate(); !error.isEmpty())
        return error;
    if (!restart && next == services && gateway)
        return {};
    const bool replacing = gateway && next.enabled;
    disconnectServices();
    // An edit must not replace a working pair of listeners with unusable ports.
    QString error;
    if (replacing && !listen(next, error)) {
        refreshServices();
        return error + "，本次更改未保存";
    }
    if (next != services)
        error = next.save(w->root);
    if (!error.isEmpty()) {
        disconnectServices();
        refreshServices();
        return error;
    }
    services = next;
    serviceError.clear();
    refreshServices();
    return {};
}

void Operations::configure() {
    QDialog dlg(w);
    dlg.setWindowTitle("REST · WebSocket · MCP");
    dlg.resize(530, 274);
    auto form = new QFormLayout(&dlg);
    auto enable = new QCheckBox("启用 API 和 MCP 服务");
    enable->setObjectName("servicesEnabled");
    enable->setChecked(services.enabled);
    form->addRow(enable);
    auto port = [](const QString &name, int value) {
        auto field = new QSpinBox;
        field->setObjectName(name);
        field->setRange(1, 65535);
        field->setValue(value);
        return field;
    };
    auto rest = port("restPort", services.restPort), mcp = port("mcpPort", services.mcpPort);
    form->addRow("REST /ws", rest);
    form->addRow("MCP /mcp", mcp);
    auto lan = new QCheckBox("允许局域网访问（仅限可信网络）");
    lan->setObjectName("serviceLan");
    lan->setChecked(services.lan);
    form->addRow(lan);
    auto edit = new QCheckBox("允许修改配置、控制设备、删除数据及调用付费模型");
    edit->setObjectName("serviceWritable");
    edit->setChecked(services.writable);
    form->addRow(edit);
    auto note = new QLabel;
    auto updateHint = [=] {
        const QString clients = lan->isChecked() ? "所有能连接到端口的客户端" : "本机程序";
        note->setText(
            "服务随软件启动恢复，无需令牌。" + clients +
            (edit->isChecked() ? "可以直接控制设备、修改配置和删除数据。" : "可以读取工程和采样数据。"));
    };
    connect(lan, &QCheckBox::toggled, note, updateHint);
    connect(edit, &QCheckBox::toggled, note, updateHint);
    updateHint();
    note->setWordWrap(true);
    form->addRow(note);
    auto message = new QLabel(serviceError);
    message->setObjectName("serviceMessage");
    message->setTextFormat(Qt::PlainText);
    message->setWordWrap(true);
    message->setVisible(!serviceError.isEmpty());
    form->addRow(message);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
        ServiceSettings next{enable->isChecked(), lan->isChecked(), edit->isChecked(), rest->value(),
                             mcp->value()};
        // Allow stopping even if the user left an unfinished port edit in the form.
        if (!next.enabled && services.enabled && !next.validate().isEmpty()) {
            next = services;
            next.enabled = false;
        }
        const auto error = applyServices(next);
        if (error.isEmpty())
            dlg.accept();
        else {
            message->setText(error);
            message->show();
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    dlg.exec();
}
} // namespace ps
