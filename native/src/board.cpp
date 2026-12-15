#include "board.h"
#include "widgets.h"
#include <QApplication>
#include <QFileDialog>
#include <QSqlError>
#include <QSqlQuery>
#include <cmath>

namespace ps {
namespace {
QVariantMap layout(const QString &name, const QVariantList &tiles) {
    return {{"name", name}, {"tiles", tiles}};
}
QByteArray json(const QVariantMap &obj) {
    return QJsonDocument(QJsonObject::fromVariantMap(obj)).toJson();
}
const QStringList kinds{"value", "gauge", "level", "status", "trend", "note", "control", "qml", "button", "timer"};
const QStringList accents{"blue", "green", "orange", "purple", "pink", "neutral"};
} // namespace
Board::Board(QString root, QObject *parent, Widgets *library)
    : QObject(parent), library(library), root(std::move(root)) {
}
Board::~Board() {
    if (db.isValid()) {
        auto key = db.connectionName();
        db.close();
        db = {};
        QSqlDatabase::removeDatabase(key);
    }
}
bool Board::fail(const QString &message) {
    problem = message;
    emit errorChanged();
    return false;
}
void Board::clearError() {
    if (!problem.isEmpty()) {
        problem.clear();
        emit errorChanged();
    }
}
bool Board::open() {
    if (!db.isValid()) {
        db = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
        db.setDatabaseName(root + "/profiles.sqlite");
    }
    if (!db.isOpen() && !db.open())
        return fail(db.lastError().text());
    QSqlQuery q(db);
    if (!q.exec(
            "CREATE TABLE IF NOT EXISTS dashboard_layouts(device INTEGER PRIMARY KEY,json TEXT NOT NULL)"))
        return fail(q.lastError().text());
    return true;
}
QStringList Board::names() const {
    QStringList labels;
    for (const auto &item : pages)
        labels << item.toMap().value("name").toString();
    return labels;
}
QString Board::title() const {
    return (editing() ? draft : pages.value(page).toMap()).value("name").toString();
}
QVariantList Board::tiles() const {
    return (editing() ? draft : pages.value(page).toMap()).value("tiles").toList();
}
QVariantList Board::defaults() const {
    QVariantList result;
    QStringList metric;
    for (const auto &v : bindings.mid(0, 4)) {
        auto b = v.toMap();
        bool state = b.value("state").toBool();
        auto key = b.value("key").toString();
        if (!state)
            metric << key;
        QVariantMap tile{{"kind", state ? "status" : "value"},
                         {"key", key},
                         {"color", state ? "green" : "neutral"},
                         {"span", 1}};
        result << tile;
    }
    if (!metric.isEmpty()) {
        result << QVariantMap{
            {"kind", "trend"}, {"key", metric.value(1, metric.first())}, {"span", 2}, {"color", "blue"}};
        auto bar = [&](QString key, QString kind, QString color) {
            auto unit = byKey.value(key).value("unit").toString();
            int max = unit == "rpm" ? 3000 : unit == "V" ? 500 : 100;
            result << QVariantMap{{"kind", kind}, {"key", key}, {"maximum", max},
                                  {"minimum", 0}, {"span", 1},  {"color", color}};
        };
        bar(metric.first(), "gauge", "green");
        if (metric.size() > 2)
            bar(metric[2], "level", "orange");
    }
    for (auto &v : result) {
        auto item = v.toMap();
        item["title"] = QStringLiteral("");
        item["raw"] = false;
        item["minimum"] = item.value("minimum", 0);
        item["maximum"] = item.value("maximum", 100);
        v = item;
    }
    return result;
}
void Board::bind(const Device &d) {
    bindings.clear();
    byKey.clear();
    for (int gi = 0; gi < d.groups.size(); ++gi) {
        const auto &group = d.groups.at(gi);
        for (const auto &p : group.points) {
            auto detail = QString("%1  ·  S%2  ·  %3").arg(group.name).arg(d.unit(group)).arg(hex(p.address));
            QVariantMap b{{"key", p.key},
                          {"name", p.name},
                          {"detail", detail},
                          {"text", p.name + "  ·  " + detail},
                          {"group", gi},
                          {"groupName", group.name},
                          {"address", p.address},
                          {"type", p.type},
                          {"bit", group.fc <= 2},
                          {"enabled", group.enabled},
                          {"unit", p.unit},
                          {"state", !p.labels.isEmpty() || group.fc <= 2},
                          {"writable", d.transport != "demo" && !d.archived &&
                                           (d.slave || group.fc == 1 || group.fc == 3)}};
            bindings << b;
            byKey[p.key] = b;
        }
    }
}
QJsonObject Board::projectData() const {
    if (!deviceId || !loaded)
        return {};
    return {{"version", 1}, {"selected", page}, {"pages", QJsonArray::fromVariantList(pages)}};
}
bool Board::decodeProject(const QJsonObject &data, QVariantList &layouts, int &index) {
    if (data.isEmpty()) {
        layouts = {layout("设备概览", defaults())};
        index = 0;
        return true;
    }
    const auto stored = data["pages"].toArray();
    index = data["selected"].toInt(-1);
    if (data["version"].toInt() != 1 || index < 0 || index >= stored.size())
        return fail("HMI 版本或默认界面无效");
    QSet<QString> labels, timerIds;
    for (QJsonValue row : stored) {
        auto name = row["name"].toString().trimmed();
        if (name.isEmpty() || labels.contains(name) || !row["tiles"].isArray())
            return fail("请检查界面名称、重复项及组件列表");
        labels.insert(name);
        QVariantList items;
        for (QJsonValue entry : row["tiles"].toArray()) {
            if (!entry.isObject() || (entry.toObject().contains("span") && entry["span"].toInt(-1) < 1))
                return fail("组件格式无效");
            auto item = entry.toObject().toVariantMap();
            if (!normalize(item, true))
                return false;
            if (item.contains("timerId")) {
                const auto id = item["timerId"].toString();
                if (timerIds.contains(id))
                    return fail("定时器编号重复");
                timerIds.insert(id);
            }
            items << item;
        }
        layouts << layout(name, items);
    }
    return true;
}
bool Board::previewLayout(const Device &device, const QJsonArray &items) {
    if (db.isValid() || loaded || editing())
        return fail("需要独立的预览实例");
    deviceId = device.id;
    bind(device);
    QVariantList normalized;
    for (const auto &entry : items) {
        auto tile = entry.toObject().toVariantMap();
        if (!normalize(tile))
            return fail(QString("第 %1 个组件 · %2").arg(normalized.size() + 1).arg(problem));
        normalized.append(tile);
    }
    pages = {layout("预览", normalized)};
    page = 0;
    emit layoutChanged();
    return true;
}
bool Board::validateProject(const Device &device, const QJsonObject &data, QString &error) {
    Board validator(QString{});
    validator.bind(device);
    QVariantList layouts;
    int index = 0;
    bool valid = validator.decodeProject(data, layouts, index);
    error = validator.error();
    return valid;
}
bool Board::setProjectData(const QJsonObject &data) {
    if (editing())
        return fail("请先保存或取消正在编辑的界面");
    QVariantList layouts;
    int index = 0;
    if (!decodeProject(data, layouts, index))
        return false;
    return persist(std::move(layouts), index);
}
void Board::setDevice(const Device &d) {
    if (editing() && deviceId == d.id)
        return;
    clearError();
    deviceId = d.id;
    previewKey.clear();
    previewTrend = false;
    draft.clear();
    snapshot.clear();
    traces.clear();
    lastSample.clear();
    page = 0;
    loaded = false;
    bind(d);
    pages = {layout("设备概览", defaults())};
    if (deviceId > 0 && open()) {
        QSqlQuery q(db);
        q.prepare("SELECT json FROM dashboard_layouts WHERE device=?");
        q.addBindValue(deviceId);
        if (!q.exec())
            fail(q.lastError().text());
        else if (q.next()) {
            auto data = QJsonDocument::fromJson(q.value(0).toByteArray()).object();
            QVariantList layouts;
            int index = 0;
            if (data.isEmpty() || !decodeProject(data, layouts, index))
                fail("无法读取已保存的 HMI，请核对工程数据库");
            else {
                pages = std::move(layouts);
                page = index;
                loaded = true;
            }
        } else
            loaded = true;
    }
    emit deviceChanged();
    emit valuesChanged();
    emit layoutChanged();
}
void Board::previewPoint(const QString &key, bool trend) {
    const auto binding = byKey.contains(key) ? key : QString();
    if (previewKey == binding && previewTrend == trend)
        return;
    previewKey = binding;
    previewTrend = trend;
    emit previewChanged();
}
void Board::refresh(const QHash<QString, Reading> &latest, bool online, const QSet<int> &paused) {
    if (!deviceId)
        return;
    QVariantMap next;
    QSet<QString> trends;
    auto items = tiles();
    // Feed just the editor's point without adding a tile to the draft or changing acquisition.
    if (!previewKey.isEmpty())
        items << QVariantMap{{"key", previewKey}, {"kind", previewTrend ? "trend" : "value"}};
    for (const auto &t : items) {
        auto item = t.toMap();
        const auto key = item.value("key").toString();
        if (item.value("kind") == "trend")
            trends.insert(key);
        if (next.contains(key) || !byKey.contains(key))
            continue;
        auto info = byKey.value(key);
        auto sample = latest.value(key);
        bool hasValue = sample.device == deviceId && sample.time > 0;
        bool valid = hasValue && sample.valid;
        bool stopped =
            online ? paused.contains(info.value("group").toInt()) : !info.value("enabled").toBool();
        bool fresh = online && !stopped && valid;
        info["fresh"] = fresh;
        info["online"] = online;
        info["valid"] = valid;
        info["number"] = valid ? sample.number : 0;
        info["physical"] = valid ? sample.physical : 0;
        info["raw"] = valid ? sample.raw : "—";
        info["display"] = valid ? sample.display : "—";
        info["alarm"] = fresh ? sample.alarm : QString();
        info["time"] = hasValue ? clockText(sample.time) : QString();
        info["status"] = stopped     ? "已暂停"
                         : !online   ? (hasValue ? "上次采样" : "未连接")
                         : !hasValue ? "等待采样"
                         : !valid    ? "数据无效"
                                     : "";
        info["writable"] = info.value("writable").toBool() && fresh;
        next.insert(key, info);
    }
    for (auto it = traces.begin(); it != traces.end();) {
        if (!trends.contains(it.key())) {
            lastSample.remove(it.key());
            it = traces.erase(it);
        } else
            ++it;
    }
    for (const auto &key : trends) {
        if (!next.contains(key))
            continue;
        const auto reading = latest.value(key);
        auto &series = traces[key];
        if (reading.device == deviceId && reading.time && reading.time != lastSample.value(key)) {
            lastSample[key] = reading.time;
            series << QVariantMap{
                {"valid", reading.valid}, {"raw", reading.number}, {"physical", reading.physical}};
            if (series.size() > 120)
                series.removeFirst();
        }
        auto value = next.value(key).toMap();
        value["trace"] = series;
        next[key] = value;
    }
    if (snapshot != next) {
        snapshot = next;
        emit valuesChanged();
    }
}
bool Board::persist(QVariantList layouts, int index) {
    if (!loaded || deviceId <= 0)
        return fail("当前界面无法保存，请核对工程目录");
    if (index < 0 || index >= layouts.size())
        return fail("请选择一个有效界面");
    QSqlQuery q(db);
    q.prepare("INSERT INTO dashboard_layouts(device,json) VALUES(?,?) "
              "ON CONFLICT(device) DO UPDATE SET json=excluded.json");
    q.addBindValue(deviceId);
    q.addBindValue(QString::fromUtf8(json({{"version", 1}, {"selected", index}, {"pages", layouts}})));
    if (!q.exec())
        return fail(q.lastError().text());
    pages = std::move(layouts);
    page = index;
    draft.clear();
    clearError();
    emit layoutChanged();
    return true;
}
bool Board::select(int index) {
    return !editing() && (index == page || persist(pages, index));
}
QString Board::uniqueName(const QString &base) const {
    const auto list = names();
    QString name = base;
    int index = 2;
    while (list.contains(name))
        name = QString("%1 %2").arg(base).arg(index++);
    return name;
}
void Board::edit(bool create) {
    if (editing() || !loaded)
        return;
    clearError();
    draft = create ? layout(uniqueName("新建界面"), {}) : pages.at(page).toMap();
    draft["new"] = create;
    emit layoutChanged();
}
void Board::cancelEdit() {
    if (!editing())
        return;
    draft.clear();
    clearError();
    emit layoutChanged();
}
bool Board::save(QString name) {
    if (!editing())
        return false;
    name = name.trimmed();
    if (name.isEmpty())
        return fail("请填写界面名称");
    auto updated = pages;
    int index = draft.value("new").toBool() ? int(pages.size()) : page;
    for (int i = 0; i < pages.size(); ++i)
        if (i != index && pages.at(i).toMap().value("name").toString() == name)
            return fail("已有同名界面");
    auto data = layout(name, tiles());
    if (index == updated.size())
        updated << data;
    else
        updated[index] = data;
    QString error;
    if (library && !library->saveUsed(updated, error))
        return fail(error);
    return persist(updated, index);
}
bool Board::erase() {
    if (editing() || pages.size() <= 1)
        return false;
    auto updated = pages;
    updated.removeAt(page);
    return persist(updated, qMin(page, int(updated.size()) - 1));
}
void Board::reset() {
    if (!editing())
        return;
    draft["tiles"] = defaults();
    clearError();
    emit layoutChanged();
}
QString Board::presetError(QString key, QString value) const {
    const auto p = byKey.value(key);
    if (!p.value("writable").toBool())
        return "请选择可写点位";
    const auto type = p.value("type").toString();
    const auto words = encode(type, value);
    if (!words || (p.value("bit").toBool() && words->first() > 1))
        return p.value("bit").toBool() ? "开关量只能写入 0 或 1" : "请输入有效的 " + type + " 原始值";
    return {};
}
bool Board::normalize(QVariantMap &item, bool allowDetached) {
    auto kind = item.value("kind").toString();
    auto key = item.value("key").toString();
    auto label = item.value("title").toString().trimmed();
    auto color = item.value("color", "blue").toString();
    bool okLow = false, okHigh = false;
    const double low = item.value("minimum", 0.).toDouble(&okLow);
    const double high = item.value("maximum", 100.).toDouble(&okHigh);
    const int span = item.value("span", 1).toInt();
    if (!kinds.contains(kind) || !accents.contains(color) || span < 1 || span > 4)
        return fail("组件类型、颜色或宽度无效");
    if (!okLow || !okHigh || !std::isfinite(low) || !std::isfinite(high) || low >= high ||
        !std::isfinite(high - low))
        return fail("请填写有效量程，最大值需大于最小值");
    const QString widget = item.value("widget").toString();
    if (kind == "qml" && (widget.size() <= 4 || !widget.endsWith(".qml", Qt::CaseInsensitive) ||
                          widget.contains(QRegularExpression(R"([/\\:\x00-\x1F])"))))
        return fail("请选择有效的 QML 小组件文件");
    const auto text = item.value("text").toString();
    if (kind == "note" && label.isEmpty() && text.trimmed().isEmpty())
        return fail("请输入文字内容");
    const bool timer = kind == "timer";
    const bool timedWrite = timer && item.value("writeOnFinish").toBool();
    const bool preset = kind == "button" || timedWrite;
    const bool needsPoint = kind != "note" && (!timer || timedWrite);
    const QString value = item.value("writeValue").toString().trimmed();
    const QString caption = item.value("caption").toString().trimmed();
    const auto duration = item.value("seconds").toInt();
    if (timer && duration <= 0)
        return fail("请输入正整数秒数");
    auto timerId = QUuid(item.value("timerId").toString());
    if (timer && (!allowDetached || timerId.isNull()))
        timerId = QUuid::createUuid();
    if (!needsPoint)
        key.clear();
    if (needsPoint && !byKey.contains(key)) {
        if (!allowDetached)
            return fail("请选择当前设备的有效点位");
        // Missing point IDs stay visibly unbound. Never guess another station by address or name.
        key.clear();
    }
    if (preset && !key.isEmpty()) {
        auto problem = presetError(key, value);
        if (!problem.isEmpty()) {
            if (!allowDetached)
                return fail(problem);
            key.clear();
        }
    }
    if (kind == "control" && !byKey.value(key).value("writable").toBool()) {
        if (!allowDetached)
            return fail("该点位不支持写入，请选择可写点位");
        key.clear();
    }
    item = {{"kind", kind}, {"key", kind == "note" ? QString() : key}, {"title", label}, {"color", color},
            {"span", span}, {"raw", item.value("raw").toBool()},       {"minimum", low}, {"maximum", high}};
    if (timer) {
        item.insert("seconds", duration);
        item.insert("writeOnFinish", timedWrite);
        item.insert("timerId", timerId.toString(QUuid::WithoutBraces));
    }
    if (kind == "button")
        item.insert("caption", caption);
    if (preset)
        item.insert("writeValue", value);
    if (kind == "note")
        item.insert("text", text);
    if (kind == "qml")
        item.insert("widget", widget);
    return true;
}
bool Board::put(int index, QVariantMap item) {
    auto list = tiles();
    if (!editing() || index < -1 || index >= list.size() || !normalize(item))
        return false;
    if (index == -1)
        list << item;
    else
        list[index] = item;
    draft["tiles"] = list;
    clearError();
    emit layoutChanged();
    return true;
}
void Board::remove(int index) {
    auto list = tiles();
    if (!editing() || index < 0 || index >= list.size())
        return;
    list.removeAt(index);
    draft["tiles"] = list;
    emit layoutChanged();
}
void Board::move(int from, int to) {
    auto list = tiles();
    if (!editing() || from == to || from < 0 || from >= list.size() || to < 0 || to >= list.size())
        return;
    list.move(from, to);
    draft["tiles"] = list;
    emit layoutChanged();
}
void Board::resize(int index, int span) {
    auto list = tiles();
    if (!editing() || index < 0 || index >= list.size() || span < 1 || span > 4)
        return;
    auto tile = list.at(index).toMap();
    tile["span"] = span;
    list[index] = tile;
    draft["tiles"] = list;
    emit layoutChanged();
}
bool Board::loadFile(const QString &path) {
    if (editing() || !loaded)
        return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return fail(f.errorString());
    auto data = QJsonDocument::fromJson(f.readAll()).object();
    if (data["format"] != "probestation-board-1" || !data["tiles"].isArray())
        return fail("无效的 HMI 文件");
    QVariantList imported;
    for (QJsonValue entry : data["tiles"].toArray()) {
        auto tile = entry.toObject().toVariantMap();
        if (!normalize(tile))
            return false;
        imported << tile;
    }
    draft = layout(uniqueName(data["name"].toString().trimmed()), imported);
    draft["new"] = true;
    clearError();
    emit layoutChanged();
    return true;
}
bool Board::saveFile(const QString &path) {
    auto data = layout(title(), tiles());
    data["format"] = "probestation-board-1";
    auto bytes = json(data);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
        return fail(f.errorString());
    clearError();
    return true;
}
void Board::importLayout() {
    const int id = deviceId;
    auto path =
        QFileDialog::getOpenFileName(QApplication::activeWindow(), "导入组件界面 JSON", {}, "JSON (*.json)");
    if (!path.isEmpty() && deviceId == id)
        loadFile(path);
}
void Board::exportLayout() {
    const int id = deviceId;
    auto path = QFileDialog::getSaveFileName(QApplication::activeWindow(), "导出当前界面 JSON",
                                             "ProbeStation-board.json", "JSON (*.json)");
    if (!path.isEmpty() && deviceId == id)
        saveFile(path);
}
} // namespace ps
