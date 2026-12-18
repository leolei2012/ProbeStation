#include "operations.h"
#include "polling.h"
#include "runtime_log.h"
#include "panels.h"
#include "board.h"
#include "gateway.h"
#include "sheets.h"
#include "window.h"
#include "assistant.h"
#include <QtWidgets>
#include <QSerialPortInfo>
namespace ps {
using J = QJsonObject;
using A = QJsonArray;
static const QStringList areas = {"", "coil", "discrete-input", "holding-register", "input-register"};
static int fcOf(const J &p) {
    return p.contains("area") ? areas.indexOf(p["area"].toString()) : p["function_code"].toInt();
}
static void check(bool condition, QString text) {
    if (!condition)
        throw std::runtime_error(text.toStdString());
}
QString Operations::revision(const Device &d) {
    return QString::fromLatin1(
        QCryptographicHash::hash(QJsonDocument(d.json()).toJson(QJsonDocument::Compact),
                                 QCryptographicHash::Sha256)
            .toHex());
}
qint64 Operations::instant(QJsonValue value) {
    if (value.isDouble())
        return value.toInteger(-1);
    auto s = value.toString();
    bool ok = false;
    auto n = s.toLongLong(&ok);
    if (ok)
        return n;
    auto t = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (!t.isValid())
        return -1;
    return t.toMSecsSinceEpoch();
}
bool Operations::changes(QString name) {
    if (name.startsWith("rest."))
        return !(name.startsWith("rest.get_") || name.startsWith("rest.ai.get_") ||
                 name.startsWith("rest.ai.list_"));
    return !(name == "routes" || name == "tools" || name.startsWith("list_") || name.startsWith("get_") ||
             name.startsWith("preview_") || name == "read_register" || name == "query_history" ||
             name == "export_history" || name == "capture_hmi");
}
QJsonArray Operations::tools(bool localDebug) {
    static const QString spec = QString::fromUtf8(R"TOOLS(
list_devices 列出设备和连接状态
get_device_health 设备通信状态 device_id
list_registers 列出分组点位及寄存器标识 device_id
get_device_snapshot 查看当前设备最近读数 device_id
read_register 查询缓存的原始值与物理值 device_id address area? slave_id? register_id?
write_register 写入工程值或指定raw原始值 device_id address value area? slave_id? register_id? method? raw?
query_history 查询历史，时间为UTC毫秒或带时区ISO，结束时间不含 device_id start end area? address? register_id? slave_id? offset? limit?
export_history 导出CSV或XLSX的base64数据 device_id start end format?
delete_history 清理未锁定历史，默认仅预览 device_id start end dry_run? expected?
list_experiments 查询实验
list_serial_ports 查询串口
get_logs 查看通信诊断 device_id
get_stats 获取采集状态
get_debug_snapshot 本机调试，查看界面、采集与写盘状态、最近事件及上次崩溃摘要 limit?
list_firmwares 查看固件库
get_data_retention 查询保留天数 device_id?
set_data_retention 设置保留策略，秒数为整天，0永久 retention_seconds device_id?
get_device_edit_snapshot 查看设备配置及版本 device_id
create_device 新建设备，默认停止 name transport? mode? ip? port? serial_path? baud_rate? slave_id? poll_interval_ms? timeout? parity? bits? stop? pollMode? frameGap? readRetries? retryDelay? connectRetry? autoResetFailThreshold? autoResetCooldown? readbackAfterWrite?
update_device 修改设备，使用原快照版本 device_id expected archived? name? mode? transport? ip? port? serial_path? baud_rate? slave_id? poll_interval_ms? timeout? parity? bits? stop? pollMode? frameGap? readRetries? retryDelay? connectRetry? autoResetFailThreshold? autoResetCooldown? readbackAfterWrite?
delete_device 归档设备并保留历史 device_id expected
set_device_active 启动或停止设备 device_id active
set_poll_interval 修改设备轮询间隔 device_id poll_interval_ms
create_group 添加分组 device_id name start_address quantity function_code? slave_id? enabled? priority? interval? frameLimit? chunkGap?
get_group_edit_snapshot 读取分组及版本 group_id
preview_group_update 预览分组更改 group_id expected_revision name? start_address? quantity? slave_id? function_code? enabled? priority? interval? frameLimit? chunkGap?
update_group 更新分组，保留点位 group_id expected_revision name? start_address? quantity? slave_id? function_code? enabled? priority? interval? frameLimit? chunkGap?
delete_group 移除分组 group_id expected
create_register 新增点位 group_id start_address data_type? alias? unit? factor? offset? decimals? enum?
get_register_edit_snapshot 查看点位及版本 register_id
update_register 修改点位 register_id expected alias? data_type? unit? factor? offset? decimals? enum?
delete_register 删除点位 register_id expected
import_points 批量修改已有点位 device_id points expected
list_alarm_rules 查询原始值告警 device_id?
get_alarm_edit_context 读取告警及版本 register_id? rule_id?
create_alarm_rule 新增原始值告警 register_id operator threshold message? expected_context
update_alarm_rule 修改原始值告警 rule_id expected_context operator? threshold? message?
delete_alarm_rule 删除原始值告警 rule_id expected_context
start_recording 定时采样录制 device_id interval_ms duration_ms addresses? slave_id?
start_trigger_recording 条件触发前后录制 device_id interval_ms trigger_address trigger_area operator threshold? before_ms after_ms trigger_slave_id? addresses? slave_id?
get_recording_interval_status 录制和设备间隔 device_id
list_recordings 录制列表
get_recording 获取录制数据 recording_id
get_recording_page 分页读取已完成的录制 recording_id offset? limit?
stop_recording 停止录制 recording_id
ask_ai 使用本机助手进行一次问答 question context? device_id?
)TOOLS");
    static const A definitions = [] {
        A result;
        for (auto line : spec.trimmed().split('\n')) {
            auto words = line.split(' ');
            auto name = words.takeFirst(), desc = words.takeFirst();
            J props;
            A required;
            for (QString k : words) {
                if (k.endsWith('?'))
                    k.chop(1);
                else
                    required.append(k);
                QString type = "string";
                if (QString(
                        " device_id address slave_id start_address quantity limit offset port baud_rate "
                        "function_code poll_interval_ms decimals retention_seconds interval_ms duration_ms "
                        "timeout bits stop frameGap readRetries retryDelay connectRetry "
                        "autoResetFailThreshold autoResetCooldown priority interval frameLimit chunkGap trigger_address "
                        "before_ms after_ms trigger_slave_id ")
                        .contains(" " + k + " "))
                    type = "integer";
                if (QStringList{"threshold", "factor", "offset"}.contains(k))
                    type = "number";
                if (QStringList{"raw", "dry_run", "active", "enabled", "archived", "readbackAfterWrite"}
                        .contains(k))
                    type = "boolean";
                if (k == "enum")
                    type = "object";
                J field{{"type", type}};
                if (k == "frameLimit") {
                    field["minimum"] = 0;
                    field["maximum"] = 2000;
                    field["description"] = "主站每帧读取上限。0 自动，FC01/02 最多 2000 位，FC03/04 最多 125 个寄存器。";
                }
                if (k == "chunkGap") {
                    field["minimum"] = -1;
                    field["maximum"] = 5000;
                    field["description"] = "同组连续读取的拆包间隔，-1 跟随工程，0 到 5000 ms 自定义。";
                }
                if (k == "start" || k == "end" || k == "value")
                    field["type"] = A{"string", "number"};
                if (k == "points" || k == "addresses")
                    field = {{"type", "array"}, {"items", J{{"type", k == "points" ? "object" : "integer"}}}};
                if (k == "area" || k == "trigger_area")
                    field["enum"] = A::fromStringList(areas.mid(1));
                props[k] = field;
            }
            result.append(
                J{{"name", name},
                  {"description", desc},
                  {"inputSchema", J{{"type", "object"}, {"properties", props}, {"required", required}}}});
        }
        for (const auto &tool : designTools())
            result.append(tool);
        return result;
    }();
    // Only the loopback MCP endpoint offers process diagnostics.
    static const A standard = [] {
        A list;
        for (QJsonValue def : definitions)
            if (def["name"] != "get_debug_snapshot")
                list.append(def);
        return list;
    }();
    return localDebug ? definitions : standard;
}
Operations::Operations(Window *window) : QObject(window), w(window) {
    auto timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &Operations::tick);
    timer->start(10);
}
void Operations::attach(Assistant *panel) {
    ai = panel;
    ai->invoke = [this](QString n, J p, Reply done) {
        if (n.startsWith("rest.") || n == "get_debug_snapshot" || n == "capture_hmi")
            return done({}, "未知工具");
        // The embedded provider adapter currently accepts text-only tool results.
        if (n == "preview_hmi")
            p["render"] = false;
        call(n, p, done);
    };
}
J Operations::reading(const Reading &r) {
    return {{"device_id", r.device},
            {"register_id", QString::number(r.device) + ":" + r.key},
            {"alias", r.name},
            {"address", r.address},
            {"area", areas.value(r.fc)},
            {"slave_id", r.unit ? QJsonValue(r.unit) : QJsonValue(QJsonValue::Null)},
            {"timestampMs", r.time},
            {"time", clockText(r.time, true)},
            {"words", r.words},
            {"raw", r.raw},
            {"rawValue", r.number},
            {"display", r.display},
            {"physical", r.display == "—" ? QJsonValue(QJsonValue::Null) : QJsonValue(r.physical)},
            {"alarm", r.alarm},
            {"quality", r.quality.isEmpty() ? (r.valid ? "good" : "invalid") : r.quality},
            {"batchId", r.batchId}};
}
void Operations::publish(const Batch &b) {
    if (!gateway)
        return;
    A rows;
    for (auto &r : b)
        rows.append(reading(r));
    gateway->publish({{"type", "samples"}, {"device_id", b.first().device}, {"data", rows}});
}
void Operations::call(QString name, J p, Reply done) {
    try {
        check(!w->closing, "正在退出");
        if (name.startsWith("rest.")) {
            if (changes(name) && name != "rest.abort" && name != "rest.ai.stop")
                check(!w->busy && !QApplication::activeModalWidget(), "请先完成当前窗口操作");
            return rest(name.mid(5), p, done);
        }
        bool found = false;
        for (QJsonValue def : tools(true))
            if (def["name"] == name) {
                found = true;
                const auto fields = def["inputSchema"]["properties"].toObject();
                for (auto it = p.constBegin(); it != p.constEnd(); ++it)
                    check(fields.contains(it.key()), "未知参数 " + it.key());
                for (auto i = fields.begin(); i != fields.end(); ++i) {
                    const auto &key = i.key();
                    if (!p.contains(key))
                        continue;
                    auto type = i.value().toObject().value("type");
                    auto value = p.value(key);
                    bool valid = type.isArray()      ? (value.isString() || value.isDouble())
                                 : type == "boolean" ? value.isBool()
                                 : type == "array"   ? value.isArray()
                                 : type == "number"  ? value.isDouble()
                                 : type == "integer"
                                     ? (value.isDouble() && value.toDouble() == value.toInteger())
                                 : type == "object" ? value.isObject()
                                                    : value.isString();
                    check(valid, "参数类型错误 " + key);
                    if (key.endsWith("_id") && value.isString())
                        check(!value.toString().isEmpty(), "标识为空");
                    if (type == "integer" && key != "retention_seconds")
                        check(value.toInteger() == value.toInt(), "整数超出范围 " + key);
                    if (key == "limit")
                        check(value.toInt() > 0 && value.toInt() <= 10000, "limit 应为 1 至 10000");
                    if (key == "offset" && (name == "query_history" || name.startsWith("get_recording")))
                        check(value.toInt(-1) >= 0, "分页偏移量无效");
                    if (key == "device_id")
                        check(value.toInt() > 0, "设备编号无效");
                }
                for (QJsonValue k : def["inputSchema"]["required"].toArray())
                    check(p.contains(k.toString()) && !p.value(k.toString()).isNull() &&
                              (!k.toString().endsWith("_id") ||
                               !p.value(k.toString()).toVariant().toString().isEmpty()),
                          "缺少参数 " + k.toString());
                break;
            }
        check(found, "未知工具");
        if (changes(name))
            check(!w->busy && !QApplication::activeModalWidget(), "请先完成当前窗口操作");
        run(name, p, done);
    } catch (const std::exception &e) {
        done({}, QString::fromUtf8(e.what()));
    }
}
void Operations::run(QString name, J p, Reply done) {
    if (name.contains("_hmi"))
        return design(name, p, done);
    auto number = [](const Device &d) { return QString::number(d.id); };
    auto profile = [&](const Device &d) {
        return J{{"id", d.id},
                 {"device_id", d.id},
                 {"name", d.name},
                 {"endpoint", d.endpoint()},
                 {"mode", d.slave ? "slave" : "master"},
                 {"transport", d.transport},
                 {"archived", d.archived},
                 {"active", w->connections.contains(d.id)},
                 {"status", w->states.value(d.id, "未启动")},
                 {"poll_interval_ms", d.interval},
                 {"expected", revision(d)}};
    };
    auto devices = w->devices;
    int id = p["device_id"].toInt();
    auto rid = p["register_id"].toString(), rule = p["rule_id"].toString(), gid = p["group_id"].toString();
    if (!rule.isEmpty())
        check(rule.count(':') == 2, "告警标识无效");
    if (!rule.isEmpty())
        rid = rule.section(':', 0, 1);
    auto context = !rid.isEmpty() ? rid : gid;
    check(rid.isEmpty() || gid.isEmpty(), "请只指定一个点位或分组");
    if (!context.isEmpty()) {
        int owner = context.section(':', 0, 0).toInt();
        check(owner > 0 && (!id || id == owner), "标识与设备不匹配");
        id = owner;
    }
    if (name == "list_devices") {
        A a;
        for (const auto &d : devices)
            a.append(profile(d));
        return done(a, {});
    }
    if (name == "get_debug_snapshot") {
        auto result = RuntimeLog::summary(w->root, qMin(100, p["limit"].toInt(30)));
        auto status = [](QToolButton *button) -> J {
            return {{"text", button->text()}, {"visible", button->isVisible()},
                    {"x", button->x()}, {"width", button->width()}};
        };
        result["deviceId"] = w->selected;
        result["page"] = w->pageTitles().value(w->page);
        result["modal"] = QApplication::activeModalWidget() != nullptr;
        result["projectMenu"] = QApplication::activePopupWidget() &&
                                QApplication::activePopupWidget()->objectName() == "projectContextMenu";
        if (w->page == 1) {
            const int panel = w->panels->current();
            result["hmi"] = J{{"type", panel ? "qml" : "components"},
                              {"index", panel ? panel : w->board->current()}, {"editing", w->board->editing()}};
        }
        result["footer"] = J{{"connection", status(w->linkStatus)},
                             {"alarms", status(w->warningStatus)}, {"storage", status(w->persistence)}};
        qint64 lastSample = 0;
        for (const auto &reading : w->latest.value(w->selected))
            lastSample = qMax(lastSample, reading.time);
        result["storage"] = J{{"lastSampleMs", lastSample},
                              {"buffered", w->pending.size()}, {"inFlight", w->inFlight},
                              {"failed", w->failedBatches.size()}, {"lastSavedSampleMs", w->lastSavedSample}};
        return done(result, {});
    }
    if (name == "get_stats")
        return done(J{{"devices", devices.size()},
                      {"active", w->connections.size()},
                      {"pending", w->inFlight + w->pending.size()}},
                    {});
    if (name == "list_firmwares")
        return done(A::fromStringList(
                        QDir(w->root + "/firmware").entryList({"*.bin"}, QDir::Files | QDir::NoSymLinks)),
                    {});
    if (name == "list_serial_ports") {
        A a;
        for (auto &port : QSerialPortInfo::availablePorts())
            a.append(J{{"path", port.portName()}, {"description", port.description()}});
        return done(a, {});
    }
    if (name == "list_alarm_rules") {
        A a;
        for (const auto &d : devices)
            if (!id || id == d.id)
                for (auto &g : d.groups)
                    for (auto &point : g.points) {
                        int index = 0;
                        for (auto &r : point.alarms) {
                            auto key = number(d) + ":" + point.key;
                            a.append(J{{"rule_id", key + ":" + QString::number(index++)},
                                       {"register_id", key},
                                       {"operator", r.op},
                                       {"threshold", r.threshold},
                                       {"message", r.message}});
                        }
                    }
        return done(a, {});
    }
    if (name.endsWith("_data_retention")) {
        check(!id || devices.contains(id), "设备不存在");
        QSettings s(w->root + "/layout.ini", QSettings::IniFormat);
        auto key = id ? "retain/" + QString::number(id) : "retain/all";
        if (name == "set_data_retention") {
            auto seconds = p["retention_seconds"].toInteger(-1);
            check(seconds >= 0 && seconds % 86400 == 0 && seconds / 86400 <= 36500, "请提供整天的秒数");
            s.setValue(key, seconds / 86400);
            s.sync();
        }
        int days = s.value(key, -1).toInt();
        if (days < 0)
            days = s.value("retain/all").toInt();
        return done(J{{"retention_seconds", qint64(days) * 86400}}, {});
    }
    if (name == "ask_ai") {
        check(ai, "助手未启用");
        QString msg = p["question"].toString() + "\n" + p["context"].toString();
        if (id) {
            check(devices.contains(id), "设备不存在");
            A data;
            for (const auto &v : w->latest.value(id))
                data.append(reading(v));
            msg += "\n" + QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact));
        }
        return ai->ask(msg, done);
    }
    if (name.contains("recording") && name != "get_recording_interval_status") {
        record(name, p, done);
        return;
    }
    if (name == "list_experiments" || name == "query_history" || name == "export_history" ||
        name == "delete_history") {
        Range range{id, instant(p.value("start")), instant(p.value("end"))};
        if (name != "list_experiments")
            check(devices.contains(id) && range.from >= 0 && range.to > range.from, "设备或时间范围无效");
        if (name == "export_history" && p.contains("format"))
            check(p.value("format") == "csv" || p.value("format") == "xlsx", "导出格式无效");
        if (p.contains("area"))
            check(fcOf(p) > 0, "未知数据区");
        w->flush();
        w->work([this, range, p, done, name, rid] {
            J out;
            QString error;
            try {
                if (name == "list_experiments") {
                    A a;
                    for (auto &e : w->history.experiments())
                        a.append(J{{"id", e.id},
                                   {"title", e.title},
                                   {"notes", e.notes},
                                   {"locked", e.locked},
                                   {"device_id", e.range.device},
                                   {"start", e.range.from},
                                   {"end", e.range.to}});
                    out["experiments"] = a;
                } else if (name == "export_history") {
                    QTemporaryDir dir;
                    check(dir.isValid(), "无法创建临时目录");
                    QFile file(dir.filePath("history.csv"));
                    bool xlsx = p["format"] == "xlsx";
                    if (xlsx)
                        historyBook(w->history, range, file.fileName());
                    else
                        w->history.exportCsv(range, file.fileName());
                    check(file.open(QIODevice::ReadOnly), "导出失败");
                    out = {{"format", xlsx ? "xlsx" : "csv"},
                           {"base64", QString::fromLatin1(file.readAll().toBase64())}};
                } else if (name == "delete_history") {
                    auto stats = w->history.stats(range);
                    auto rev = QString("%1:%2:%3:%4:%5:%6:%7")
                                   .arg(range.device)
                                   .arg(range.from)
                                   .arg(range.to)
                                   .arg(stats.count)
                                   .arg(stats.protectedRows)
                                   .arg(stats.first)
                                   .arg(stats.last);
                    bool dry = p["dry_run"].toBool(true);
                    if (!dry) {
                        check(p["expected"].toString() == rev, "请重新预览");
                        w->history.clean(range, stats);
                    }
                    out = {{"affected_rows", stats.count - stats.protectedRows},
                           {"protected_rows", stats.protectedRows},
                           {"dry_run", dry},
                           {"expected", rev}};
                } else {
                    A data;
                    int n = qBound(1, p.value("limit").toInt(200), 10000),
                        offset = qMax(0, p.value("offset").toInt());
                    auto rows = w->history.rows(range, n + 1, offset, fcOf(p), p.value("address").toInt(-1),
                                                p.value("slave_id").toInt(), rid.section(':', 1));
                    for (const auto &v : rows) {
                        if (data.size() == n)
                            break;
                        data.append(reading(v));
                    }
                    out = {
                        {"rows", data}, {"hasMore", rows.size() > n}, {"nextOffset", offset + data.size()}};
                }
            } catch (const std::exception &e) {
                error = QString::fromUtf8(e.what());
            }
            w->post([done, out, error] { done(out, error); });
        });
        return;
    }
    bool creating = name == "create_device";
    check(creating || devices.contains(id), "设备不存在");
    auto d = creating ? Device() : devices.value(id);
    const auto rev = revision(d);
    if (name == "get_device_health" || name == "get_recording_interval_status") {
        auto info = profile(d);
        if (auto c = w->connections.value(id)) {
            const auto &health = c->masterStatus();
            if (!health.link.isEmpty()) {
                info["transport_status"] = health.link;
                info["transport_ready"] = health.ready;
                info["modbus_status"] = health.modbus;
                info["failed_groups"] = health.failed;
                info["enabled_groups"] = health.enabled;
            }
            info["schedule"] = c->pollStats();
            info["requests"] = c->requestCount();
            info["connections"] = c->clientCount();
        }
        return done(info, {});
    }
    if (name == "get_logs")
        return done(A::fromStringList(w->logs.value(id)), {});
    if (name == "set_device_active") {
        check(p["active"].isBool() && !d.archived, "请提供布尔 active，归档设备需先恢复");
        if (p["active"].toBool() != w->connections.contains(id))
            w->toggleDevice(id);
        check(w->connections.contains(id) == p["active"].toBool(), "无法启动或停止，请查看诊断");
        return done(profile(d), {});
    }
    if (name == "get_device_snapshot") {
        A a;
        for (auto &r : w->latest.value(id))
            a.append(reading(r));
        return done(a, {});
    }
    int gi = -1, pi = -1, matches = 0;
    A points;
    auto config = d.json();
    for (int i = 0; i < d.groups.size(); ++i) {
        const auto &g = d.groups[i];
        auto group = number(d) + ":" + QString::number(i);
        if (group == gid)
            gi = i;
        for (int j = 0; j < g.points.size(); ++j) {
            const auto &point = g.points[j];
            auto key = number(d) + ":" + point.key;
            if (name == "list_registers") {
                auto field = config.value("groups")
                                 .toArray()
                                 .at(i)
                                 .toObject()
                                 .value("points")
                                 .toArray()
                                 .at(j)
                                 .toObject();
                field["register_id"] = key;
                field["group_id"] = group;
                field["group_name"] = g.name;
                field["slave_id"] = d.unit(g);
                field["area"] = areas.value(g.fc);
                points.append(field);
            }
            if (name == "write_register" || name == "read_register") {
                if (p["address"].toInt(-1) != point.address || (p.contains("area") && fcOf(p) != g.fc) ||
                    (p.contains("slave_id") && p["slave_id"].toInt() != d.unit(g)) ||
                    (!rid.isEmpty() && rid != key))
                    continue;
            } else if (rid != key)
                continue;
            ++matches;
            gi = i;
            pi = j;
        }
    }
    if (name == "list_registers")
        return done(points, {});
    if (name == "read_register" || name == "write_register") {
        check(matches == 1, "未匹配到唯一点位，请检查地址、数据区、站号和 register_id");
        const auto &point = d.groups[gi].points[pi];
        if (name == "read_register") {
            check(w->latest[id].contains(point.key), "尚无采样");
            return done(reading(w->latest[id][point.key]), {});
        }
        auto c = w->connections.value(id);
        check(c, "设备未运行");
        QString text = p["value"].toVariant().toString();
        if (!p["raw"].toBool()) {
            bool ok = false;
            double physical = text.toDouble(&ok);
            check(ok && point.factor != 0, "工程值或系数无效");
            double raw = (physical - point.offset) / point.factor;
            if (point.type.startsWith("float") || point.type.startsWith("q"))
                text = QString::number(raw, 'g', 17);
            else {
                check(qIsFinite(raw) && qAbs(raw) < 9007199254740992. && qAbs(raw - qRound64(raw)) < 1e-7,
                      "工程值不能精确编码，或请传 raw=true");
                text = QString::number(qRound64(raw), point.type.startsWith("hex")   ? 16
                                                      : point.type.startsWith("bin") ? 2
                                                                                     : 10);
            }
        }
        auto words = encode(point.type, text);
        check(words.has_value(), "数值超出范围或格式错误");
        auto method = p["method"].toString("auto");
        check(QStringList{"auto", "single", "multiple", "multi"}.contains(method),
              "写法应为 single 或 multiple");
        check(method != "single" || words->size() == 1, "多字数据必须多写");
        auto guard = new QObject(this);
        connect(
            c, &Channel::written, guard,
            [guard, done](QString msg, bool ok) {
                guard->deleteLater();
                done(J{{"ok", ok}, {"message", msg}}, ok ? QString() : msg);
            },
            Qt::SingleShotConnection);
        auto error =
            c->submit(gi, pi, *words, method == "multiple" || method == "multi" || words->size() > 1);
        if (!error.isEmpty()) {
            delete guard;
            done({}, error);
        }
        return;
    }
    if (name == "create_register" || name == "update_group" || name == "delete_group" || !gid.isEmpty())
        check(gi >= 0 && gi < d.groups.size(), "分组不存在");
    if (name.endsWith("_alarm_rule") || name == "update_register" || name == "delete_register")
        check(gi >= 0 && gi < d.groups.size() && pi >= 0 && pi < d.groups[gi].points.size(), "点位不存在");
    if (!rid.isEmpty())
        check(pi >= 0, "点位不存在");
    auto applyGroupFields = [&](Group &g) {
        g.fc = p.value("function_code").toInt(g.fc);
        g.unit = p.value("slave_id").toInt(g.unit);
        g.name = p.value("name").toString(g.name);
        g.start = p.value("start_address").toInt(g.start);
        g.count = p.value("quantity").toInt(g.count);
        g.interval = p.value("interval").toInt(g.interval);
        g.priority = p.value("priority").toInt(g.priority);
        if (p.contains("frameLimit")) {
            g.frameLimit = p.value("frameLimit").toInt(-1);
            check(!d.slave || g.frameLimit == 0, "从站没有主动读取拆包策略");
        }
        if (p.contains("chunkGap")) {
            g.chunkGap = p.value("chunkGap").toInt(-2);
            check(!d.slave || g.chunkGap == -1, "从站没有主动读取拆包间隔");
        }
        g.enabled = p.value("enabled").toBool(g.enabled);
    };
    if (name.startsWith("get_") || name == "preview_group_update") {
        J out{{"device_id", id},
              {"expected", rev},
              {"expected_revision", rev},
              {"expected_context", rev},
              {"configuration", config}};
        if (gi >= 0)
            out["group"] = config["groups"].toArray().at(gi);
        if (pi >= 0)
            out["register"] = out["group"].toObject()["points"].toArray().at(pi);
        if (!rule.isEmpty()) {
            bool ok = false;
            auto index = rule.section(':', 2).toInt(&ok);
            auto rules = out["register"].toObject()["rules"].toArray();
            check(ok && index >= 0 && index < rules.size(), "告警不存在");
            out["rule"] = rules.at(index);
        }
        if (name == "preview_group_update") {
            check(p["expected_revision"] == rev, "分组已变更");
            auto &candidate = d.groups[gi];
            applyGroupFields(candidate);
            const auto error = d.validate();
            check(error.isEmpty(), error);
            if (!d.slave) {
                QString problem;
                const auto frames = planFrames(candidate, &problem);
                check(!frames.isEmpty(), problem);
                A sizes;
                // The plan is keyed by address offset. Return sizes in wire order.
                for (int pos = 0; pos < candidate.count;) {
                    const int size = frames.value(pos);
                    sizes.append(size);
                    pos += size;
                }
                out["frameSizes"] = sizes;
                out["frameCount"] = sizes.size();
                out["effectiveChunkGapMs"] = sizes.size() > 1 && d.transport != "demo"
                                                ? QJsonValue(chunkGapMs(d, candidate.chunkGap))
                                                : QJsonValue(QJsonValue::Null);
            }
            out["proposed"] = p;
        }
        return done(out, {});
    }
    check(!w->connections.contains(id), "请先停止采集再修改配置");
    for (auto k : {"expected", "expected_context", "expected_revision"})
        if (p.contains(k))
            check(p[k].toString() == rev, "配置已变更，请重新核对");
    auto changePoint = [&](Point &point, const J &args) {
        auto before = point;
        if (args.contains("alias"))
            point.name = args["alias"].toString();
        if (args.contains("data_type"))
            point.type = args["data_type"].toString();
        if (args.contains("unit"))
            point.unit = args["unit"].toString();
        if (args.contains("factor"))
            point.factor = args["factor"].toDouble(qQNaN());
        if (args.contains("offset"))
            point.offset = args["offset"].toDouble(qQNaN());
        if (args.contains("decimals"))
            point.decimals = args["decimals"].toInt(-1);
        if (args.contains("enum"))
            point.labels = args["enum"].toObject();
        if (before.type != point.type || before.factor != point.factor || before.offset != point.offset ||
            before.unit != point.unit)
            point.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    };
    if (creating || name == "update_device" || name == "set_poll_interval") {
        d.archived = p.value("archived").toBool(d.archived);
        d.timeout = p.value("timeout").toInt(d.timeout);
        d.stop = p.value("stop").toInt(d.stop);
        d.parity = p.value("parity").toString(d.parity);
        d.bits = p.value("bits").toInt(d.bits);
        d.pollMode = p.value("pollMode").toString(d.pollMode);
        d.frameGap = p.value("frameGap").toInt(d.frameGap);
        d.readRetries = p.value("readRetries").toInt(d.readRetries);
        d.retryDelay = p.value("retryDelay").toInt(d.retryDelay);
        d.connectRetry = p.value("connectRetry").toInt(d.connectRetry);
        d.autoResetFailThreshold = p.value("autoResetFailThreshold").toInt(d.autoResetFailThreshold);
        d.autoResetCooldown = p.value("autoResetCooldown").toInt(d.autoResetCooldown);
        d.readbackAfterWrite = p.value("readbackAfterWrite").toBool(d.readbackAfterWrite);
        d.name = p["name"].toString(d.name);
        d.host = p["ip"].toString(d.host);
        d.transport = p["transport"].toString(d.transport);
        d.port = p["port"].toInt(d.port);
        d.path = p["serial_path"].toString(d.path);
        d.baud = p["baud_rate"].toInt(d.baud);
        d.interval = p["poll_interval_ms"].toInt(d.interval);
        d.slaveId = p["slave_id"].toInt(d.slaveId);
        if (p.contains("mode")) {
            check(p["mode"] == "master" || p["mode"] == "slave", "角色无效");
            d.slave = p["mode"] == "slave";
        }
        if (creating) {
            Group g;
            g.unit = d.slaveId;
            g.enabled = false;
            g.name = "默认分组";
            d.groups << g;
        } else if (d.endpoint() != devices[id].endpoint() || d.slave != devices[id].slave ||
                   d.slaveId != devices[id].slaveId)
            for (auto &g : d.groups)
                for (auto &point : g.points)
                    point.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    } else if (name == "delete_device")
        d.archived = true;
    else if (name == "create_group" || name == "update_group") {
        bool create = name == "create_group";
        Group g = create ? Group() : d.groups.at(gi);
        if (create)
            g.unit = d.slaveId;
        const auto old = g;
        applyGroupFields(g);
        if (create) {
            check(g.start >= 0 && g.start < 65536 && g.count > 0 && g.count <= 65536 - g.start, "无效范围");
            g.points.reserve(g.count);
            for (int i = 0; i < g.count; ++i) {
                Point pt;
                pt.address = g.start + i;
                pt.name = hex(pt.address);
                pt.type = g.fc > 2 ? "int16" : "uint16";
                g.points << pt;
            }
            d.groups << g;
        } else {
            if (g.unit != old.unit || g.fc != old.fc)
                for (auto &point : g.points)
                    point.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
            d.groups[gi] = g;
        }
    } else if (name == "delete_group")
        d.groups.removeAt(gi);
    else if (name == "create_register") {
        Point point;
        point.address = p["start_address"].toInt(-1);
        point.name = hex(point.address);
        changePoint(point, p);
        d.groups[gi].points << point;
    } else if (name == "update_register")
        changePoint(d.groups[gi].points[pi], p);
    else if (name == "delete_register")
        d.groups[gi].points.removeAt(pi);
    else if (name == "import_points") {
        for (QJsonValue v : p["points"].toArray()) {
            auto args = v.toObject();
            int n = 0;
            for (auto &g : d.groups)
                for (auto &pt : g.points)
                    if ((args.contains("register_id") ? args["register_id"] == number(d) + ":" + pt.key
                                                      : args["address"].toInt(-1) == pt.address) &&
                        (!args.contains("slave_id") || args["slave_id"] == d.unit(g))) {
                        changePoint(pt, args);
                        ++n;
                    }
            check(n == 1, "点位不存在或不唯一");
        }
    } else if (name.endsWith("_alarm_rule")) {
        auto &rules = d.groups[gi].points[pi].alarms;
        bool add = name == "create_alarm_rule", ok = false;
        int i = rule.section(':', 2).toInt(&ok);
        check(add || (ok && i >= 0 && i < rules.size()), "告警不存在");
        if (name == "delete_alarm_rule")
            rules.removeAt(i);
        else {
            Rule r = add ? Rule() : rules.at(i);
            r.op = p["operator"].toString(r.op);
            r.threshold = p["threshold"].toDouble(r.threshold);
            r.message = p["message"].toString(r.message);
            check(QStringList{"<", ">", "==", "=", "!=", ">=", "<="}.contains(r.op), "不支持的比较符");
            if (add)
                rules << r;
            else
                rules[i] = r;
        }
    } else
        throw std::runtime_error("工具参数无效");
    QString error;
    bool saved = w->saveProfile(d, error);
    check(saved, error);
    done(profile(d), {});
}
void Operations::record(QString name, J p, Reply done) {
    auto metadata = [](const Recording &s) {
        return J{{"recording_id", s.id},     {"device_id", s.request["device_id"]},
                 {"started", s.start},       {"triggered", s.fired},
                 {"finished", s.done},       {"reason", s.reason},
                 {"count", s.samples.size()}};
    };
    if (name == "list_recordings") {
        A data;
        for (auto &s : sessions)
            data.append(metadata(s));
        return done(data, {});
    }
    if (name.startsWith("start_")) {
        check(w->connections.contains(p["device_id"].toInt()), "设备未启动");
        check(p["interval_ms"].toInt() > 0, "采样间隔无效");
        if (name == "start_trigger_recording") {
            check(areas.indexOf(p["trigger_area"].toString()) > 0 && p["before_ms"].toInt(-1) >= 0 &&
                      p["after_ms"].toInt(-1) >= 0,
                  "触发参数无效");
            check(p["operator"] == "changed" || p["threshold"].isDouble(), "需要触发阈值");
        } else
            check(p["duration_ms"].toInt() > 0, "持续时长无效");
        Recording s;
        s.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        s.request = p;
        s.start = QDateTime::currentMSecsSinceEpoch();
        sessions.insert(s.id, s);
        tick();
        return done(metadata(sessions[s.id]), {});
    }
    auto id = p["recording_id"].toString();
    check(sessions.contains(id), "录制不存在");
    auto &s = sessions[id];
    if (name == "stop_recording") {
        s.done = true;
        s.reason = "手动停止";
        return done(metadata(s), {});
    }
    check(name != "get_recording_page" || s.done, "分页前请结束录制");
    int start = qMax(0, p["offset"].toInt()),
        limit = qMax(1, p["limit"].toInt(name == "get_recording" ? int(s.samples.size()) : 200));
    auto out = metadata(s);
    A data;
    for (auto &row : s.samples.mid(start, limit))
        data.append(row);
    out["samples"] = data;
    out["snapshotId"] = s.id;
    out["hasMore"] = start + data.size() < s.samples.size();
    done(out, {});
}
void Operations::tick() {
    auto now = QDateTime::currentMSecsSinceEpoch();
    for (auto &s : sessions) {
        if (s.done)
            continue;
        const auto &p = s.request;
        int id = p["device_id"].toInt();
        bool trigger = p.contains("trigger_address");
        if (!w->connections.contains(id)) {
            s.done = true;
            s.reason = "通道停止";
            continue;
        }
        if (trigger ? s.fired && now >= s.fired + p["after_ms"].toInt()
                    : now >= s.start + p["duration_ms"].toInt()) {
            s.done = true;
            s.reason = "完成";
            continue;
        }
        if (now < s.next)
            continue;
        s.next = now + p["interval_ms"].toInt();
        auto subset = p["addresses"].toArray();
        A rows;
        int triggers = 0;
        for (auto &r : std::as_const(w->latest[id])) {
            if (trigger && !s.fired && r.valid && r.address == p["trigger_address"].toInt() &&
                areas.value(r.fc) == p["trigger_area"].toString() &&
                r.unit == p["trigger_slave_id"].toInt(r.unit)) {
                triggers++;
                if (triggers > 1) {
                    s.done = true;
                    s.reason = "触发点不唯一";
                    break;
                }
                auto op = p["operator"].toString();
                bool hit = op == "changed" ? (s.previous && *s.previous != r.number)
                                           : Rule{op, {}, p["threshold"].toDouble()}.triggered(r.number);
                s.previous = r.number;
                if (hit)
                    s.fired = now;
            }
            if ((subset.isEmpty() || subset.contains(r.address)) && p["slave_id"].toInt(r.unit) == r.unit)
                rows.append(reading(r));
        }
        if (!rows.isEmpty())
            s.samples.append(J{{"timestampMs", now}, {"data", rows}});
        if (trigger && !s.fired)
            while (!s.samples.isEmpty() &&
                   s.samples.first()["timestampMs"].toInteger() < now - p["before_ms"].toInt())
                s.samples.removeFirst();
    }
}
} // namespace ps
