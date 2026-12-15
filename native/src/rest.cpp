#include "operations.h"
#include "gateway.h"
#include "window.h"
#include "assistant.h"
#include "firmware.h"
#include "sheets.h"
#include <QtConcurrent>
#include <QtWidgets>
namespace ps {
using J = QJsonObject;
using A = QJsonArray;
namespace {
void require(bool ok, QString message) {
    if (!ok)
        throw std::invalid_argument(message.toStdString());
}
QString uuid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}
QByteArray fileBytes(QString path) {
    QFile f(path);
    require(f.open(QIODevice::ReadOnly), "无法打开文件");
    auto data = f.readAll();
    require(f.error() == QFile::NoError && !data.isEmpty(), "读取失败或空文件");
    return data;
}
QByteArray upload(const J &p) {
    auto data =
        QByteArray::fromBase64(p["base64"].toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    require(!data.isEmpty(), "请传入有效的 base64 文件数据");
    return data;
}
void saveBytes(QString path, const QByteArray &data) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly | QIODevice::NewOnly), "文件已存在或不可写");
    if (file.write(data) != data.size() || !file.flush()) {
        file.remove();
        throw std::runtime_error("文件保存失败");
    }
}
QString digest(const QByteArray &data) {
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}
J experimentInfo(const Experiment &e) {
    return {{"id", e.id},        {"device_id", e.range.device}, {"start", e.range.from},
            {"end", e.range.to}, {"locked", e.locked},          {"title", e.title},
            {"notes", e.notes}};
}
void validateDevice(const Device &d) {
    auto msg = d.validate();
    require(msg.isEmpty(), msg);
    for (auto &g : d.groups)
        for (auto &point : g.points) {
            require(!point.key.contains(':') && !point.key.contains('/'), "点位 ID 无效");
            for (auto &r : point.alarms)
                require(QStringList{"<", ">", "=", "==", "!=", ">=", "<="}.contains(r.op), "告警条件无效");
        }
}
} // namespace
void Operations::firmwareRequest(QString action, const J p, Reply done) {
    if (action == "get_upgrade")
        return done(upgradeStatus, {});
    if (action == "abort") {
        require(bool(cancelUpgrade), "没有升级任务");
        cancelUpgrade->store(true);
        upgradeStatus["state"] = "stopping";
        emit w->firmwareChanged();
        return done(upgradeStatus, {});
    }
    auto file = p["file"].toString();
    static const QRegularExpression allowed(R"(^[\p{L}0-9_-][\p{L}0-9_ .-]{0,155}\.bin$)",
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression reserved(R"(^(con|prn|aux|nul|com[1-9]|lpt[1-9])\.)",
                                             QRegularExpression::CaseInsensitiveOption);
    require(allowed.match(file).hasMatch() && !reserved.match(file).hasMatch(),
            "请提供固件库中的 BIN 文件名");
    QDir lib(w->root + "/firmware");
    auto path = lib.filePath(file);
    require(!QFileInfo(lib.path()).isSymLink() && !QFileInfo(path).isSymLink(), "禁止链接");
    if (action == "upload") {
        auto bytes = upload(p);
        require(bytes.size() <= 128 * 65535 && QDir().mkpath(lib.path()), "文件过大或目录不可用");
        saveBytes(path, bytes);
        emit w->firmwareLibraryChanged();
    }
    require(QFileInfo(path).isFile() && QFileInfo(path).size() <= 128 * 65535, "固件不存在或过大");
    auto image = fileBytes(path);
    auto hash = digest(image);
    J info{{"file", file},
           {"sha256", hash},
           {"bytes", image.size()},
           {"checksum", qint64(iap::checksum(image))}};
    if (action == "upload" || action == "get_firmware")
        return done(info, {});
    require(p["sha256"] == hash, "请核对固件 SHA-256");
    if (action == "delete_firmware") {
        require(QFile::remove(path), "无法移除固件");
        emit w->firmwareLibraryChanged();
        return done(info, {});
    }
    int id = p["device_id"].toInt(), station = p["slave_id"].toInt(),
        chunk = p.contains("chunk") ? p["chunk"].toInt() : 128;
    auto d = w->devices.value(id);
    require(p["confirm"] == true && w->devices.contains(id) && p["expected"] == revision(d),
            "请确认设备配置版本和升级操作");
    require(!d.archived && !d.slave && d.transport != "demo" && !w->connections.contains(id),
            "请使用已停止的主站设备");
    require(station >= 1 && station <= 247 && chunk >= 1 && chunk <= 128 && image.size() <= chunk * 65535,
            "目标站号或分块大小无效");
    for (int other : w->connections.keys()) {
        auto active = w->devices.value(other);
        require(d.endpoint().compare(active.endpoint(), Qt::CaseInsensitive) != 0 &&
                    !(d.transport == "rtu" && active.transport == "rtu" &&
                      d.path.compare(active.path, Qt::CaseInsensitive) == 0),
                "请先停止同通道采集");
    }
    auto cancel = std::make_shared<std::atomic_bool>(false);
    auto watcher = new QFutureWatcher<QString>(this);
    w->busy = true;
    cancelUpgrade = cancel;
    upgradeStatus = {{"state", "running"},  {"progress", 0}, {"device_id", id},
                     {"slave_id", station}, {"file", file},  {"sha256", hash}};
    emit w->firmwareChanged();
    w->updateState();
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, id] {
        auto msg = watcher->result();
        watcher->deleteLater();
        w->busy = false;
        upgradeStatus["state"] = msg.isEmpty() ? "completed" : (cancelUpgrade->load() ? "aborted" : "failed");
        upgradeStatus["message"] = msg.isEmpty() ? QString("设备已应答，请核对固件版本") : msg;
        cancelUpgrade.reset();
        emit w->firmwareChanged();
        w->updateState();
        w->log(id, "升级 · " + upgradeStatus.value("message").toString());
    });
    watcher->setFuture(QtConcurrent::run([this, d, station, image, chunk, cancel]() -> QString {
        try {
            iap::flash(d, station, image, chunk, *cancel, [this, cancel](int n) {
                QMetaObject::invokeMethod(this, [this, cancel, n] {
                    if (cancelUpgrade == cancel && upgradeStatus["progress"].toInt() != n) {
                        upgradeStatus["progress"] = n;
                        emit w->firmwareChanged();
                    }
                });
            });
            return {};
        } catch (const std::exception &e) {
            return QString::fromUtf8(e.what());
        }
    }));
    done(upgradeStatus, {});
}
void Operations::exportRequest(QString action, const J p, Reply done) {
    if (action == "get_exports") {
        A items;
        for (const auto &task : std::as_const(exports))
            items.append(task.info);
        return done(items, {});
    }
    if (p.contains("job_id")) {
        auto key = p["job_id"].toString();
        require(exports.contains(key), "导出任务不存在");
        auto &task = exports[key];
        auto directory = w->root + "/exports/" + key;
        if (action == "cancel_export") {
            require(task.info.value("state") == "running", "任务已结束");
            task.cancel->store(true);
            task.info["state"] = "stopping";
        } else if (action == "reveal_export") {
            require(QDesktopServices::openUrl(QUrl::fromLocalFile(directory)), "无法打开目录");
        } else if (action == "get_export_file") {
            int id = p["device_id"].toInt();
            require(task.info.value("completed").toArray().contains(id), "文件尚未生成");
            auto name = QString("device-%1.").arg(id) + task.info.value("format").toString();
            auto path = directory + "/" + name;
            require(!QFileInfo(path).isSymLink() && !QFileInfo(directory).isSymLink(), "禁止链接");
            return done(J{{"file", name}, {"base64", QString::fromLatin1(fileBytes(path).toBase64())}}, {});
        }
        return done(task.info, {});
    }
    qint64 start = instant(p["start"]), end = instant(p["end"]);
    auto format = p["format"].toString("csv");
    require(start >= 0 && end > start && (format == "csv" || format == "xlsx"), "请检查时段及导出格式");
    QList<int> ids;
    for (QJsonValue v : p["devices"].toArray()) {
        int id = v.toInt();
        require(id > 0 && w->devices.contains(id) && !ids.contains(id), "设备不存在或重复");
        ids.append(id);
    }
    require(!ids.isEmpty(), "请指定 devices 编号数组");
    w->flush();
    if (action == "get_export_estimate") {
        w->work([this, ids, start, end, done] {
            A items;
            QString error;
            try {
                for (int id : ids)
                    items.append(J{{"device_id", id}, {"rows", w->history.stats({id, start, end}).count}});
            } catch (const std::exception &e) {
                error = QString::fromUtf8(e.what());
            }
            w->post([done, items, error] { done(items, error); });
        });
        return;
    }
    auto key = uuid();
    auto directory = w->root + "/exports/" + key;
    require(QDir().mkpath(directory), "无法创建导出目录");
    auto &task = exports[key];
    auto cancel = task.cancel;
    task.info = {
        {"id", key}, {"state", "running"}, {"format", format}, {"total", ids.size()}, {"completed", A{}}};
    w->work([this, start, end, directory, key, cancel, ids, format] {
        A completed;
        QString error;
        try {
            for (int id : ids) {
                if (cancel->load())
                    break;
                auto path = QString("%1/device-%2.").arg(directory).arg(id) + format;
                if (format == "csv")
                    w->history.exportCsv({id, start, end}, path);
                else
                    historyBook(w->history, {id, start, end}, path);
                if (cancel->load()) {
                    QFile::remove(path);
                    break;
                }
                completed.append(id);
                w->post([this, key, completed] { exports[key].info["completed"] = completed; });
            }
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        w->post([this, key, cancel, error] {
            auto &info = exports[key].info;
            info["state"] = !error.isEmpty() ? "failed" : cancel->load() ? "cancelled" : "completed";
            if (!error.isEmpty())
                info["error"] = error;
        });
    });
    done(task.info, {});
}
void Operations::rest(QString action, const J p, Reply done) {
    if (action.endsWith("_export") || action == "get_exports" || action == "get_export_estimate" ||
        action == "get_export_file") {
        if (action != "get_experiment_export")
            return exportRequest(action, p, done);
    }
    if (action.startsWith("ai.")) {
        require(ai, "助手未启用");
        return ai->service(action.mid(3), p, done);
    }
    if (QStringList{"get_upgrade", "abort", "get_firmware", "delete_firmware", "upgrade", "upload"}.contains(
            action))
        return firmwareRequest(action, p, done);
    if (action == "stop" || action == "restart") {
        require(gateway && p["confirm"] == true, "请确认操作");
        auto current = gateway;
        auto next = services;
        next.enabled = action == "restart";
        if (next.enabled) {
            if (p.contains("rest_port"))
                next.restPort = p["rest_port"].toInt();
            if (p.contains("mcp_port"))
                next.mcpPort = p["mcp_port"].toInt();
            require(next.validate().isEmpty(), "端口无效");
        }
        done(J{{"accepted", true}}, {});
        QTimer::singleShot(0, current, [this, current, next] {
            if (gateway != current)
                return;
            const auto error = applyServices(next, true);
            if (!error.isEmpty())
                w->notify(error);
        });
        return;
    }
    int id = p["device_id"].toInt();
    if (p.contains("device_id"))
        require(id > 0 && w->devices.contains(id), "设备不存在");
    if (action == "get_storage")
        return done(J{{"pending", w->pending.size()},
                      {"in_flight", w->inFlight},
                      {"failed", w->failedBatches.size()},
                      {"saving", w->saving},
                      {"backing_up", w->backingUp}},
                    {});
    if (action == "get_diagnostics_pause" || action == "set_diagnostics_pause") {
        if (action == "set_diagnostics_pause") {
            require(p["paused"].isBool(), "请传入布尔值 paused");
            w->pause->setChecked(p["paused"].toBool());
        }
        return done(J{{"paused", w->pause->isChecked()}}, {});
    }
    if (action == "get_dashboard") {
        A data;
        int alarms = 0, invalid = 0;
        qint64 newest = 0;
        for (const auto &r : w->latest.value(id)) {
            data.append(reading(r));
            alarms += !r.alarm.isEmpty();
            invalid += !r.valid;
            newest = qMax(newest, r.time);
        }
        return call("get_device_health", {{"device_id", id}}, [=](QJsonValue status, QString error) {
            done(J{{"health", status},
                   {"latest", data},
                   {"invalid", invalid},
                   {"alarms", alarms},
                   {"lastMs", newest}},
                 error);
        });
    }
    if (action == "get_logs" || action == "clear_logs" || action == "get_issues") {
        A items;
        for (const auto &d : std::as_const(w->devices)) {
            if (id && d.id != id)
                continue;
            if (action == "get_issues") {
                if (w->failed.contains(d.id))
                    items.append(J{{"device_id", d.id}, {"error", w->states.value(d.id)}});
                for (auto &r : w->latest.value(d.id))
                    if (!r.valid || !r.alarm.isEmpty())
                        items.append(reading(r));
            } else {
                auto lines = w->logs.value(d.id);
                items.append(J{{"device_id", d.id},
                               {"count", lines.size()},
                               {"lines", action == "clear_logs" ? A{} : A::fromStringList(lines)}});
                if (action == "clear_logs") {
                    require(p["confirm"] == true, "请确认清空诊断");
                    w->logs.remove(d.id);
                    if (d.id == w->selected)
                        w->diagnostics->clear();
                }
            }
        }
        return done(items, {});
    }
    if (action == "get_config" || action == "get_preview" || action == "import_config") {
        A configs;
        if (action == "get_config") {
            for (auto &d : std::as_const(w->devices))
                configs.append(d.json());
            return done(J{{"devices", configs}}, {});
        }
        QList<Device> devices;
        for (QJsonValue item : p["devices"].toArray()) {
            Device d = Device::parse(item.toObject());
            validateDevice(d);
            devices.append(d);
            configs.append(d.json());
        }
        require(!devices.isEmpty(), "请提交设备配置数组");
        if (action == "get_preview")
            return done(J{{"devices", configs}}, {});
        require(p["confirm"] == true, "请确认导入为新设备");
        QString error;
        auto ok = w->config.importDevices(devices, error);
        require(ok, error);
        A ids;
        for (auto &d : devices) {
            w->devices.insert(d.id, d);
            ids.append(d.id);
        }
        w->populate(w->selected ? w->selected : devices.first().id);
        return done(J{{"ids", ids}}, {});
    }
    if (action == "get_backups" || action == "schedule_backup" || action == "backup" ||
        action == "restore_backup") {
        QSettings s(w->root + "/layout.ini", QSettings::IniFormat);
        if (action == "schedule_backup") {
            require(p["enabled"].isBool(), "缺少 enabled");
            s.setValue("backup/enabled", p["enabled"].toBool());
            s.sync();
            require(s.status() == QSettings::NoError, "备份计划保存失败");
        }
        if (action == "backup") {
            require(!w->backingUp && w->failedBatches.isEmpty(), "正在备份或有未保存采样");
            w->backupProject();
            require(w->backingUp, "备份未开始");
        }
        QDir dir(w->root + "/backups");
        A items;
        for (auto &item : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                                        QDir::Name | QDir::Reversed)) {
            if (!QRegularExpression("^[0-9]{8}-[0-9]{6}-[0-9]{3}$").match(item).hasMatch())
                continue;
            auto a = QFileInfo(dir.filePath(item + "/profiles.sqlite")),
                 b = QFileInfo(dir.filePath(item + "/history.duckdb"));
            if (!a.isFile() || !b.isFile() || a.isSymLink() || b.isSymLink())
                continue;
            if (action == "restore_backup" && p["backup_id"] == item) {
                require(p["confirm"] == true, "请确认恢复为独立副本");
                auto copy = w->root + "/restored/" + uuid();
                require(QDir().mkpath(copy) && QFile::copy(a.filePath(), copy + "/profiles.sqlite") &&
                            QFile::copy(b.filePath(), copy + "/history.duckdb"),
                        "恢复失败");
                return done(J{{"directory", copy}}, {});
            }
            items.append(J{{"id", item}, {"bytes", a.size() + b.size()}});
        }
        require(action != "restore_backup", "备份不存在");
        return done(
            J{{"daily", s.value("backup/enabled").toBool()}, {"running", w->backingUp}, {"items", items}},
            {});
    }
    int index = -1;
    if (p.contains("group_id")) {
        auto gid = p["group_id"].toString();
        bool ok = false;
        int owner = gid.section(':', 0, 0).toInt();
        index = gid.section(':', 1).toInt(&ok);
        require(ok && index >= 0 && w->devices.contains(owner) && (!id || id == owner) &&
                    index < w->devices.value(owner).groups.size(),
                "分组不存在");
        id = owner;
    }
    Device d = w->devices.value(id);
    auto channel = w->connections.value(id);
    if (action == "get_slave") {
        require(d.slave, "设备未配置为从站");
        return done(J{{"active", bool(channel)},
                      {"slave_id", d.slaveId},
                      {"requests", channel ? channel->requestCount() : 0},
                      {"connections", channel ? channel->clientCount() : 0},
                      {"status", w->states.value(id)}},
                    {});
    }
    if (action == "get_groups" || action == "get_schedule" || action == "get_points") {
        A groups;
        auto defs = d.json()["groups"].toArray();
        for (int i = 0; i < defs.size(); ++i) {
            auto g = defs.at(i).toObject();
            g.remove("points");
            g["group_id"] = QString::number(id) + ":" + QString::number(i);
            g["paused"] = channel ? channel->paused(i) : !d.groups.at(i).enabled;
            groups.append(g);
        }
        if (action == "get_points") {
            auto gid = p["group_id"];
            return call("list_registers", {{"device_id", id}}, [gid, done](QJsonValue v, QString e) {
                A result;
                for (QJsonValue point : v.toArray())
                    if (point["group_id"] == gid)
                        result.append(point);
                done(result, e);
            });
        }
        if (action == "get_schedule") {
            require(!d.slave, "从站没有轮询计划");
            J out = d.json();
            out["groups"] = groups;
            out["stats"] = channel ? channel->pollStats() : J{};
            return done(out, {});
        }
        return done(groups, {});
    }
    if (action == "pause") {
        require(channel && p["paused"].isBool() && channel->setPaused(index, p["paused"].toBool()),
                "请指定运行中主站分组及 paused");
        return done(J{{"paused", channel->paused(index)}}, {});
    }
    if (action == "get_book") {
        QTemporaryDir dir;
        require(dir.isValid(), "临时目录不可用");
        auto path = dir.filePath("points.xlsx");
        exportPoints(d, path);
        return done(J{{"format", "xlsx"}, {"base64", QString::fromLatin1(fileBytes(path).toBase64())}}, {});
    }
    if (action == "clone" || action == "get_clone" || action == "import_book" || action == "replace_points") {
        auto rev = revision(d);
        if (action == "get_clone" || action == "clone") {
            d.id = 0;
            d.archived = false;
            d.name = p["name"].toString(d.name + " 副本");
            if (action == "get_clone")
                return done(J{{"configuration", d.json()}, {"expected", rev}}, {});
            for (auto &g : d.groups)
                for (auto &pt : g.points)
                    pt.key = uuid();
        } else {
            require(!channel, "请先停止采集");
            if (action == "import_book") {
                require(p["format"] == "xlsx" || p["format"] == "mbp", "请选择 xlsx 或 mbp");
                QTemporaryDir dir;
                require(dir.isValid(), "临时目录不可用");
                auto path = dir.filePath("points." + p["format"].toString());
                saveBytes(path, upload(p));
                d.groups = p["format"] == "xlsx" ? importPoints(path) : importMbp(path);
            } else {
                require(index >= 0 && p["points"].isArray(), "请提交 points 数组");
                auto config = d.json();
                auto groups = config["groups"].toArray();
                auto group = groups.at(index).toObject();
                auto points = p["points"].toArray();
                for (int i = 0; i < points.size(); ++i) {
                    auto pt = points.at(i).toObject();
                    require(pt["address"].isDouble() && pt["address"].toInt(-1) >= 0, "点位地址无效");
                    pt["key"] = uuid();
                    points[i] = pt;
                }
                group["points"] = points;
                groups[index] = group;
                config["groups"] = groups;
                d = Device::parse(config);
                d.id = id;
            }
        }
        validateDevice(d);
        if (p["dry_run"] == true)
            return done(J{{"configuration", d.json()}, {"expected", rev}}, {});
        require(p["expected"] == rev, "请核对配置版本");
        QString error;
        auto ok = w->saveProfile(d, error);
        require(ok, error);
        return done(J{{"device_id", d.id}, {"expected", revision(d)}}, {});
    }
    Range range{id, instant(p["start"]), instant(p["end"])};
    if (QStringList{"get_coverage", "get_series", "get_curve", "get_alarms", "create_experiment"}.contains(
            action))
        require(id && range.from >= 0 && range.to > range.from, "设备或时间范围无效");
    int limit = p.contains("limit") ? p["limit"].toInt(-1) : 200,
        offset = p.contains("offset") ? p["offset"].toInt(-1) : 0;
    require(limit > 0 && limit <= 10000 && offset >= 0, "分页参数无效");
    w->flush();
    w->work([this, action, p, done, id, range, limit, offset] {
        QJsonValue result;
        QString error;
        auto &h = w->history;
        try {
            if (action == "get_database")
                result = h.summary(id);
            else if (action == "checkpoint") {
                h.checkpoint(id);
                result = J{{"ok", true}};
            } else if (action == "get_coverage") {
                auto s = h.stats(range);
                result = J{{"count", s.count},
                           {"first", s.first},
                           {"last", s.last},
                           {"protected_rows", s.protectedRows}};
            } else if (action == "get_alarms")
                result = h.alarms(range, limit, offset);
            else if (action == "get_series") {
                A list;
                for (auto &pair : h.signalsFor(range))
                    list.append(
                        J{{"register_id", QString::number(id) + ":" + pair.first}, {"name", pair.second}});
                result = list;
            } else if (action == "get_curve") {
                auto rid = p["register_id"].toString();
                require(rid.startsWith(QString::number(id) + ":") && !rid.section(':', 1).isEmpty(),
                        "请指定本设备点位");
                auto trace = h.trace(range, rid.section(':', 1), p["raw"].toBool());
                A points;
                for (auto &pt : trace.points)
                    points.append(A{pt.x(), pt.y()});
                result = J{{"title", trace.title}, {"unit", trace.unit}, {"points", points}};
            } else if (action.endsWith("experiment") || action == "get_experiment_export") {
                auto items = h.experiments();
                QSet<QString> before;
                Experiment e;
                for (auto &item : items) {
                    before.insert(item.id);
                    if (item.id == p["experiment_id"].toString())
                        e = item;
                }
                if (action == "create_experiment")
                    e.range = range;
                else
                    require(!e.id.isEmpty(), "实验不存在");
                if (action == "delete_experiment") {
                    h.forget(e.id, e.range.device);
                    result = J{{"deleted", e.id}};
                } else if (action == "get_experiment_export") {
                    auto r = e.range;
                    w->post([this, r, p, done] {
                        call("export_history",
                             {{"device_id", r.device},
                              {"start", r.from},
                              {"end", r.to},
                              {"format", p["format"].toString("csv")}},
                             done);
                    });
                    return;
                } else {
                    if (action != "get_experiment") {
                        require(!p.contains("locked") || p["locked"].isBool(), "锁定状态应为布尔值");
                        e.title = p["title"].toString(e.title);
                        e.notes = p["notes"].toString(e.notes);
                        e.locked = p["locked"].toBool(e.locked);
                        h.save(e);
                        if (e.id.isEmpty())
                            for (auto &item : h.experiments())
                                if (!before.contains(item.id)) {
                                    e = item;
                                    break;
                                }
                    }
                    result = experimentInfo(e);
                }
            } else
                throw std::invalid_argument("未知接口");
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        w->post([this, done, result, error, action] {
            if (error.isEmpty() && changes("rest." + action) && action.endsWith("experiment"))
                w->loadExperiments();
            done(result, error);
        });
    });
}
} // namespace ps
