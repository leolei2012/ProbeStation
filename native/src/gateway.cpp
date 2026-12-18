#include "gateway.h"
#include "mcpdocs.h"
#include <QtHttpServer>
#include <QtWebSockets>
namespace ps {
using Answer = QHttpServerResponder;
using Method = QHttpServerRequest::Method;
using Code = Answer::StatusCode;
Gateway::Gateway(QObject *p, Call handler) : QObject(p), call(std::move(handler)) {
}
bool Gateway::accepts(const QHttpServerRequest &r) const {
    // Requests can still arrive on keep-alive connections while a stopped server is being deleted.
    return active && r.value("origin").isEmpty() && r.value("sec-fetch-site") != "cross-site";
}
int Gateway::port(bool tools) const {
    return (tools ? mcp : api)->servers().first()->serverPort();
}
void Gateway::stop() {
    active = false;
    for (auto s : {api, mcp})
        if (s)
            for (auto l : s->servers())
                l->close();
    const auto clients = sockets;
    for (auto s : clients)
        s->close();
}
void Gateway::publish(QJsonObject data) {
    if (sockets.isEmpty())
        return;
    auto body = QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact));
    for (auto s : std::as_const(sockets))
        if (s->bytesToWrite() < 1024 * 1024)
            s->sendTextMessage(body);
}
bool Gateway::start(bool lan, int restPort, int mcpPort, bool allowWrite, QString &error) {
    writable = allowWrite;
    api = new QHttpServer(this);
    mcp = new QHttpServer(this);
    for (auto server : {api, mcp}) {
        auto listener = new QTcpServer(server);
        const auto port = server == api ? restPort : mcpPort;
        if (!listener->listen(lan ? QHostAddress::AnyIPv4 : QHostAddress::LocalHost, port) ||
            !server->bind(listener)) {
            error = QString("%1 端口 %2 监听失败 · %3")
                        .arg(server == api ? "REST" : "MCP").arg(port).arg(listener->errorString());
            listener->close();
            for (auto s : {api, mcp})
                for (auto l : s->servers())
                    l->close();
            return false;
        }
    }
    active = true;
    using Upgrade = QHttpServerWebSocketUpgradeResponse;
    api->addWebSocketUpgradeVerifier(this, [this](const QHttpServerRequest &r) {
        return accepts(r) && r.url().path() == "/ws" ? Upgrade::accept() : Upgrade::deny(403, "Denied");
    });
    connect(api, &QHttpServer::newWebSocketConnection, this, [this] {
        auto ptr = api->nextPendingWebSocketConnection();
        if (!ptr)
            return;
        auto s = ptr.release();
        s->setParent(this);
        sockets << s;
        connect(s, &QWebSocket::disconnected, this, [this, s] {
            sockets.removeAll(s);
            s->deleteLater();
        });
    });
    mcp->setMissingHandler(this, [this](const QHttpServerRequest &r, Answer &res) {
        if (r.url().path() != "/mcp")
            return res.write(Code::NotFound);
        if (!accepts(r))
            return res.write(Code::Forbidden);
        if (r.method() != Method::Post)
            return res.write(Code::MethodNotAllowed);
        auto obj = QJsonDocument::fromJson(r.body()).object();
        auto method = obj.value("method").toString();
        auto params = obj.value("params").toObject();
        auto id = obj.value("id");
        if (method.startsWith("notifications/") && id.isUndefined())
            return res.write(Code::Accepted);
        auto out = std::make_shared<Answer>(std::move(res));
        auto send = [out, id](QJsonObject value, int code = 0) {
            QJsonObject rpc{{"jsonrpc", "2.0"}, {"id", id.isUndefined() ? QJsonValue(QJsonValue::Null) : id}};
            if (code) {
                value["code"] = code;
                rpc["error"] = value;
            } else
                rpc["result"] = value;
            out->write(QJsonDocument(rpc));
        };
        if (id.isUndefined() || obj["jsonrpc"] != "2.0")
            return send({{"message", "Invalid Request"}}, -32600);
        const bool local = r.remoteAddress().isLoopback();
        const McpDocs docs(local, writable);
        if (method == "initialize") {
            auto v = params["protocolVersion"].toString();
            if (!QStringList{"2024-11-05", "2025-03-26", "2025-06-18", "2025-11-25"}.contains(v))
                v = "2025-06-18";
            const QJsonObject serverInfo{{"name", "probestation-qt"},
                                         {"version", QCoreApplication::applicationVersion()}};
            return send({{"protocolVersion", v},
                         {"serverInfo", serverInfo},
                         {"instructions", docs.instructions()},
                         {"capabilities", QJsonObject{{"tools", QJsonObject{}}, {"resources", QJsonObject{}}}}});
        }
        if (method == "ping")
            return send({});
        if (method == "resources/list")
            return send({{"resources", docs.resources()}});
        if (method == "resources/templates/list")
            return send({{"resourceTemplates", docs.templates()}});
        if (method == "resources/read") {
            const auto uri = params.value("uri").toString();
            if (uri.isEmpty())
                return send({{"message", "需要文档 URI"}}, -32602);
            const auto text = docs.read(uri);
            if (text.isEmpty())
                return send({{"message", "未找到可用文档"}, {"data", QJsonObject{{"uri", uri}}}}, -32002);
            const QJsonObject page{{"uri", uri}, {"mimeType", "text/markdown"}, {"text", text}};
            return send({{"contents", QJsonArray{page}}});
        }
        if (method == "tools/list")
            return send({{"tools", docs.tools()}});
        if (method != "tools/call")
            return send({{"message", "Method not found"}}, -32601);
        QString name = params["name"].toString();
        if (name == McpDocs::toolName)
            return send(docs.call(params.value("arguments")));
        if (name.startsWith("rest.") || (!local && name == "get_debug_snapshot"))
            return send({{"message", "未知工具"}}, -32602);
        if (!writable && Operations::changes(name))
            return send({{"message", "服务为只读"}}, -32602);
        call(name, params["arguments"].toObject(), [send, name](QJsonValue data, QString error) {
            // MCP clients can display the image directly. Keep binary data out of the text block.
            QJsonArray content;
            if (error.isEmpty() && (name == "capture_hmi" || name == "preview_hmi")) {
                auto result = data.toObject();
                const auto png = result.take("png_base64").toString();
                if (!png.isEmpty())
                    content.append(QJsonObject{{"type", "image"}, {"mimeType", "image/png"}, {"data", png}});
                data = result;
            }
            auto text = error.isEmpty()
                            ? QString::fromUtf8(
                                  QJsonDocument::fromVariant(data.toVariant()).toJson(QJsonDocument::Compact))
                            : error;
            content.prepend(QJsonObject{{"type", "text"}, {"text", text}});
            send({{"isError", !error.isEmpty()}, {"content", content}});
        });
    });
    struct Route {
        Method method;
        QString verb, path, action;
    };
    static const QList<Route> routes = {
        {Method::Get, "GET", "/api/devices", "list_devices"},
        {Method::Post, "POST", "/api/devices", "create_device"},
        {Method::Get, "GET", "/api/devices/:device_id", "get_device_edit_snapshot"},
        {Method::Patch, "PATCH", "/api/devices/:device_id", "update_device"},
        {Method::Delete, "DELETE", "/api/devices/:device_id", "delete_device"},
        {Method::Post, "POST", "/api/devices/:device_id/clone", "rest.clone"},
        {Method::Post, "POST", "/api/devices/:device_id/clone-preview", "rest.get_clone"},
        {Method::Put, "PUT", "/api/devices/:device_id/active", "set_device_active"},
        {Method::Get, "GET", "/api/devices/:device_id/health", "get_device_health"},
        {Method::Get, "GET", "/api/devices/:device_id/dashboard", "rest.get_dashboard"},
        {Method::Get, "GET", "/api/devices/:device_id/schedule", "rest.get_schedule"},
        {Method::Get, "GET", "/api/devices/:device_id/latest", "get_device_snapshot"},
        {Method::Get, "GET", "/api/devices/:device_id/diagnostics", "get_logs"},
        {Method::Delete, "DELETE", "/api/devices/:device_id/diagnostics", "rest.clear_logs"},
        {Method::Get, "GET", "/api/devices/:device_id/issues", "rest.get_issues"},
        {Method::Get, "GET", "/api/devices/:device_id/slave", "rest.get_slave"},
        {Method::Get, "GET", "/api/devices/:device_id/groups", "rest.get_groups"},
        {Method::Post, "POST", "/api/devices/:device_id/groups", "create_group"},
        {Method::Get, "GET", "/api/devices/:device_id/registers", "list_registers"},
        {Method::Patch, "PATCH", "/api/devices/:device_id/registers", "import_points"},
        {Method::Get, "GET", "/api/devices/:device_id/points/book", "rest.get_book"},
        {Method::Post, "POST", "/api/devices/:device_id/points/import", "rest.import_book"},
        {Method::Get, "GET", "/api/devices/:device_id/reading", "read_register"},
        {Method::Post, "POST", "/api/devices/:device_id/write", "write_register"},
        {Method::Get, "GET", "/api/groups/:group_id", "get_group_edit_snapshot"},
        {Method::Patch, "PATCH", "/api/groups/:group_id", "update_group"},
        {Method::Delete, "DELETE", "/api/groups/:group_id", "delete_group"},
        {Method::Post, "POST", "/api/groups/:group_id/preview", "preview_group_update"},
        {Method::Put, "PUT", "/api/groups/:group_id/paused", "rest.pause"},
        {Method::Get, "GET", "/api/groups/:group_id/registers", "rest.get_points"},
        {Method::Post, "POST", "/api/groups/:group_id/registers", "create_register"},
        {Method::Put, "PUT", "/api/groups/:group_id/registers", "rest.replace_points"},
        {Method::Get, "GET", "/api/registers/:register_id", "get_register_edit_snapshot"},
        {Method::Patch, "PATCH", "/api/registers/:register_id", "update_register"},
        {Method::Delete, "DELETE", "/api/registers/:register_id", "delete_register"},
        {Method::Get, "GET", "/api/registers/:register_id/alarms", "get_alarm_edit_context"},
        {Method::Post, "POST", "/api/registers/:register_id/alarms", "create_alarm_rule"},
        {Method::Get, "GET", "/api/alarms", "list_alarm_rules"},
        {Method::Get, "GET", "/api/alarms/:rule_id", "get_alarm_edit_context"},
        {Method::Patch, "PATCH", "/api/alarms/:rule_id", "update_alarm_rule"},
        {Method::Delete, "DELETE", "/api/alarms/:rule_id", "delete_alarm_rule"},
        {Method::Get, "GET", "/api/diagnostics", "rest.get_logs"},
        {Method::Get, "GET", "/api/diagnostics/paused", "rest.get_diagnostics_pause"},
        {Method::Put, "PUT", "/api/diagnostics/paused", "rest.set_diagnostics_pause"},
        {Method::Delete, "DELETE", "/api/diagnostics", "rest.clear_logs"},
        {Method::Get, "GET", "/api/issues", "rest.get_issues"},
        {Method::Get, "GET", "/api/serial-ports", "list_serial_ports"},
        {Method::Get, "GET", "/api/stats", "get_stats"},
        {Method::Get, "GET", "/api/recordings", "list_recordings"},
        {Method::Post, "POST", "/api/recordings", "start_recording"},
        {Method::Post, "POST", "/api/recordings/trigger", "start_trigger_recording"},
        {Method::Get, "GET", "/api/recordings/:recording_id", "get_recording"},
        {Method::Get, "GET", "/api/recordings/:recording_id/page", "get_recording_page"},
        {Method::Post, "POST", "/api/recordings/:recording_id/stop", "stop_recording"},
        {Method::Get, "GET", "/api/devices/:device_id/recording", "get_recording_interval_status"},
        {Method::Get, "GET", "/api/history", "query_history"},
        {Method::Get, "GET", "/api/history/series", "rest.get_series"},
        {Method::Get, "GET", "/api/history/curve", "rest.get_curve"},
        {Method::Get, "GET", "/api/history/alarms", "rest.get_alarms"},
        {Method::Get, "GET", "/api/history/export", "export_history"},
        {Method::Get, "GET", "/api/exports", "rest.get_exports"},
        {Method::Post, "POST", "/api/exports/estimate", "rest.get_export_estimate"},
        {Method::Post, "POST", "/api/exports", "rest.start_export"},
        {Method::Get, "GET", "/api/exports/:job_id", "rest.get_export"},
        {Method::Get, "GET", "/api/exports/:job_id/:device_id", "rest.get_export_file"},
        {Method::Post, "POST", "/api/exports/:job_id/reveal", "rest.reveal_export"},
        {Method::Delete, "DELETE", "/api/exports/:job_id", "rest.cancel_export"},
        {Method::Post, "POST", "/api/history/cleanup", "delete_history"},
        {Method::Get, "GET", "/api/database", "rest.get_database"},
        {Method::Get, "GET", "/api/database/coverage", "rest.get_coverage"},
        {Method::Get, "GET", "/api/database/storage", "rest.get_storage"},
        {Method::Get, "GET", "/api/database/retention", "get_data_retention"},
        {Method::Put, "PUT", "/api/database/retention", "set_data_retention"},
        {Method::Post, "POST", "/api/database/checkpoint", "rest.checkpoint"},
        {Method::Get, "GET", "/api/database/backups", "rest.get_backups"},
        {Method::Post, "POST", "/api/database/backups", "rest.backup"},
        {Method::Put, "PUT", "/api/database/backups/schedule", "rest.schedule_backup"},
        {Method::Post, "POST", "/api/database/backups/:backup_id/restore", "rest.restore_backup"},
        {Method::Get, "GET", "/api/experiments", "list_experiments"},
        {Method::Post, "POST", "/api/experiments", "rest.create_experiment"},
        {Method::Get, "GET", "/api/experiments/:experiment_id", "rest.get_experiment"},
        {Method::Patch, "PATCH", "/api/experiments/:experiment_id", "rest.edit_experiment"},
        {Method::Delete, "DELETE", "/api/experiments/:experiment_id", "rest.delete_experiment"},
        {Method::Get, "GET", "/api/experiments/:experiment_id/export", "rest.get_experiment_export"},
        {Method::Get, "GET", "/api/config", "rest.get_config"},
        {Method::Post, "POST", "/api/config/preview", "rest.get_preview"},
        {Method::Post, "POST", "/api/config/import", "rest.import_config"},
        {Method::Get, "GET", "/api/firmware", "list_firmwares"},
        {Method::Post, "POST", "/api/firmware", "rest.upload"},
        {Method::Get, "GET", "/api/firmware/:file", "rest.get_firmware"},
        {Method::Delete, "DELETE", "/api/firmware/:file", "rest.delete_firmware"},
        {Method::Get, "GET", "/api/upgrade", "rest.get_upgrade"},
        {Method::Post, "POST", "/api/upgrade", "rest.upgrade"},
        {Method::Delete, "DELETE", "/api/upgrade", "rest.abort"},
        {Method::Get, "GET", "/api/ai/providers", "rest.ai.list_providers"},
        {Method::Put, "PUT", "/api/ai/providers/:id", "rest.ai.save_provider"},
        {Method::Delete, "DELETE", "/api/ai/providers/:id", "rest.ai.delete_provider"},
        {Method::Get, "GET", "/api/ai/models", "rest.ai.list_models"},
        {Method::Post, "POST", "/api/ai/models", "rest.ai.discover_models"},
        {Method::Get, "GET", "/api/ai/settings", "rest.ai.get_settings"},
        {Method::Put, "PUT", "/api/ai/settings", "rest.ai.select_model"},
        {Method::Get, "GET", "/api/ai/session", "rest.ai.get_session"},
        {Method::Delete, "DELETE", "/api/ai/session", "rest.ai.clear_session"},
        {Method::Post, "POST", "/api/ai/session/messages", "rest.ai.message"},
        {Method::Post, "POST", "/api/ai/session/compact", "rest.ai.compact"},
        {Method::Post, "POST", "/api/ai/session/stop", "rest.ai.stop"},
        {Method::Post, "POST", "/api/ai/ask", "rest.ai.ask"},
        {Method::Post, "POST", "/api/ai/test", "rest.ai.test"},
        {Method::Get, "GET", "/api/services", "rest.get_services"},
        {Method::Post, "POST", "/api/services/restart", "rest.restart"},
        {Method::Post, "POST", "/api/services/stop", "rest.stop"},
        {Method::Get, "GET", "/api/routes", "routes"},
        {Method::Get, "GET", "/api/tools", "tools"},
        {Method::Post, "POST", "/api/tools/:tool", "tool"}};
    api->setMissingHandler(this, [this](const QHttpServerRequest &r, Answer &res) {
        if (!accepts(r))
            return res.write(Code::Forbidden);
        auto error = [&](QString msg, Code code = Code::BadRequest) {
            res.write(QJsonDocument(QJsonObject{{"error", msg}}), code);
        };
        const auto path = r.url().path().split('/');
        bool matched = false;
        QString name;
        QJsonObject args;
        for (const auto &route : routes) {
            auto parts = route.path.split('/');
            if (parts.size() != path.size())
                continue;
            QJsonObject ids;
            bool ok = true;
            for (int i = 0; i < parts.size(); ++i) {
                const auto &k = parts.at(i);
                if (k.startsWith(':') && !path.at(i).isEmpty())
                    ids[k.mid(1)] = path.at(i);
                else if (k != path.at(i)) {
                    ok = false;
                    break;
                }
            }
            if (!ok)
                continue;
            matched = true;
            if (route.method != r.method())
                continue;
            name = route.action;
            args = ids;
            break;
        }
        if (!matched)
            return error("接口不存在", Code::NotFound);
        if (name.isEmpty())
            return error("请求方法错误", Code::MethodNotAllowed);
        const bool local = r.remoteAddress().isLoopback();
        auto restricted = [](const QString &action) {
            return action.startsWith("rest.ai.") || action == "rest.restart" || action == "rest.stop" ||
                   action == "rest.restore_backup" || action == "rest.reveal_export";
        };
        if (name == "routes") {
            QJsonArray list;
            for (auto &route : routes)
                if ((local || !restricted(route.action)) &&
                    (writable || route.action == "tool" || !Operations::changes(route.action)))
                    list.append(
                        QJsonObject{{"method", route.verb}, {"path", route.path}, {"action", route.action}});
            return res.write(QJsonDocument(list));
        }
        if (name == "tools" || name == "tool") {
            QJsonArray list;
            bool found = false;
            for (QJsonValue def : Operations::tools()) {
                auto tool = def["name"].toString();
                if (tool == args.value("tool").toString())
                    found = true;
                if (writable || !Operations::changes(tool))
                    list.append(def);
            }
            if (name == "tools")
                return res.write(QJsonDocument(list));
            if (!found)
                return error("工具不存在", Code::NotFound);
            name = args.take("tool").toString();
        }
        if (!local && restricted(name))
            return error("仅允许本机操作", Code::Forbidden);
        if (!writable && Operations::changes(name))
            return error("服务为只读", Code::Forbidden);
        if (args.contains("device_id")) {
            int id = args.value("device_id").toString().toInt();
            if (id <= 0)
                return error("设备编号无效");
            args["device_id"] = id;
        }
        if (r.method() == Method::Get) {
            if (!r.body().isEmpty())
                return error("GET 请使用查询参数");
            for (auto [key, value] : r.query().queryItems(QUrl::FullyDecoded)) {
                if (args.contains(key))
                    return error("重复参数 " + key);
                bool ok = false;
                auto n = value.toLongLong(&ok);
                if (key == "raw" && (value == "true" || value == "false"))
                    args[key] = value == "true";
                else if (ok && key != "id" && key != "model")
                    args[key] = n;
                else
                    args[key] = value;
            }
        } else {
            if (!r.query().isEmpty())
                return error("请使用 JSON 请求体");
            if (!r.body().isEmpty()) {
                auto body = QJsonDocument::fromJson(r.body());
                if (!body.isObject())
                    return error("请求体应为 JSON 对象");
                auto obj = body.object();
                for (auto i = obj.begin(); i != obj.end(); ++i) {
                    if (args.contains(i.key()))
                        return error("路径参数不能覆盖 " + i.key());
                    args[i.key()] = i.value();
                }
            }
        }
        if (name == "rest.get_services") {
            return res.write(QJsonDocument(
                QJsonObject{{"rest_port", port(false)},
                            {"mcp_port", port(true)},
                            {"writable", writable},
                            {"lan", api->servers().first()->serverAddress() == QHostAddress::AnyIPv4},
                            {"websockets", sockets.size()}}));
        }
        auto out = std::make_shared<Answer>(std::move(res));
        call(name, args, [out](QJsonValue data, QString error) {
            if (error.isEmpty())
                out->write(QJsonDocument::fromVariant(data.toVariant()));
            else
                out->write(QJsonDocument(QJsonObject{{"error", error}}), Code::BadRequest);
        });
    });
    return true;
}
} // namespace ps
