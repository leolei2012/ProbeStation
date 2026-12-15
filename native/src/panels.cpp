#include "panels.h"
#include <QtWidgets>
#include <QQmlComponent>
#include <QQmlContext>

namespace ps {
namespace {
QString panelKey(int deviceId) {
    return "project/" + QString::number(deviceId) + "/";
}
bool isExample(int index) {
    return index == 1 || index == 2;
}
int savedExample(int selected, int previous) {
    if (isExample(selected))
        return selected;
    return isExample(previous) ? previous : 0;
}
QJsonObject bundledPanel(int choice) {
    QFile source(choice == 1 ? ":/examples/DriveConsole.qml" : ":/examples/Overview.qml");
    if (!source.open(QIODevice::ReadOnly))
        return {};
    return {{"name", choice == 1 ? "驱动仪表" : "点位总览"}, {"source", QString::fromUtf8(source.readAll())}};
}
QString fingerprint(const QJsonObject &entry) {
    return QCryptographicHash::hash(entry["source"].toString().toUtf8(), QCryptographicHash::Sha256).toHex();
}
} // namespace
void Probe::requestWrite(const QString &key) {
    if (online && byKey.contains(key) && !byKey.value(key).toMap()["paused"].toBool())
        emit writeRequested(key);
}
Panels::Panels(const QString &root, QWidget *owner)
    : QObject(owner), window(owner), settings(root + "/interfaces.ini", QSettings::IniFormat) {
    connect(&probe, &Probe::writeRequested, this, [this](const QString &key) {
        if (!item || !item->isVisible())
            return;
        const auto old = item;
        QTimer::singleShot(0, this, [this, old, key] {
            if (old && item == old && old->isVisible())
                emit writeRequested(key);
        });
    });
}
Panels::~Panels() {
    detach();
}
bool Panels::availableFor(int deviceId) const {
    if (deviceId <= 0)
        return false;
    if (deviceId == device.id)
        return available();
    const auto cached = availability.constFind(deviceId);
    if (cached != availability.cend())
        return cached.value();
    const auto key = panelKey(deviceId);
    const bool result =
        settings.value(key + "components").toBool() || isExample(settings.value(key + "current").toInt()) ||
        isExample(settings.value(key + "example").toInt()) ||
        !QJsonDocument::fromJson(settings.value(key + "interfaces").toByteArray()).array().isEmpty();
    availability.insert(deviceId, result);
    return result;
}
QString Panels::exampleDir() const {
    return QCoreApplication::applicationDirPath() + "/examples";
}
void Panels::browse() {
    QDesktopServices::openUrl(QUrl::fromLocalFile(exampleDir()));
}
QStringList Panels::names() const {
    QStringList list{"组件式 HMI", "驱动仪表", "点位总览"};
    for (QJsonValue entry : entries) {
        // The switcher already labels QML pages. Preserve filenames in project data.
        auto name = entry["name"].toString();
        if (name.size() > 4 && name.endsWith(".qml", Qt::CaseInsensitive))
            name.chop(4);
        QString title = name;
        for (int suffix = 2; list.contains(title); ++suffix)
            title = name + " (" + QString::number(suffix) + ")";
        list << title;
    }
    return list;
}
void Panels::dismiss() {
    if (!problem.isEmpty()) {
        problem.clear();
        emit errorChanged();
    }
}
bool Panels::fail(QString reason) {
    problem = reason;
    emit errorChanged();
    return false;
}
void Panels::release() {
    delete item.data();
    engine.reset();
}
void Panels::detach() {
    release();
    if (host)
        disconnect(host, nullptr, this, nullptr);
    host.clear();
}
void Panels::resize() {
    if (item && host)
        item->setSize(host->size());
}
void Panels::attach(QObject *container) {
    auto target = qobject_cast<QQuickItem *>(container);
    if (target == host)
        return;
    detach();
    host = target;
    if (!host)
        return;
    connect(host, &QQuickItem::widthChanged, this, &Panels::resize);
    connect(host, &QQuickItem::heightChanged, this, &Panels::resize);
    if (index > 0)
        select(index);
}
QJsonObject Panels::projectData() const {
    auto portable = entries;
    for (int i = 0; i < portable.size(); i++) {
        auto entry = portable.at(i).toObject();
        entry.remove("path");
        portable[i] = entry;
    }
    QJsonObject data{{"selected", index}, {"interfaces", portable}};
    if (!templates.isEmpty())
        data["templates"] = templates;
    if (componentBoard)
        data["components"] = true;
    if (exampleIndex && exampleIndex != index)
        data["example"] = exampleIndex;
    return data;
}
bool Panels::validate(const QJsonObject &data) {
    if (data.isEmpty())
        return true;
    if ((data.contains("components") && !data["components"].isBool()) || !data["interfaces"].isArray() ||
        (data.contains("example") && !isExample(data["example"].toInt())))
        return false;
    auto items = data["interfaces"].toArray();
    for (QJsonValue entry : items)
        if (entry["name"].toString().trimmed().isEmpty() || entry["source"].toString().trimmed().isEmpty())
            return false;
    if (data.contains("templates")) {
        if (!data["templates"].isObject())
            return false;
        const auto examples = data["templates"].toObject();
        for (const auto &key : examples.keys()) {
            const auto entry = examples[key].toObject();
            if ((key != "1" && key != "2") || entry["name"].toString().trimmed().isEmpty() ||
                entry["source"].toString().trimmed().isEmpty() || entry.size() != 2)
                return false;
        }
    }
    int i = data["selected"].toInt(-1);
    return i >= 0 && i <= items.size() + 2;
}
void Panels::setProjectData(const QJsonObject &data) {
    release();
    dismiss();
    entries = {};
    templates = data["templates"].toObject();
    for (QJsonValue entry : data["interfaces"].toArray())
        entries.append(QJsonObject{{"name", entry["name"]}, {"source", entry["source"]}});
    index = data["selected"].toInt();
    componentBoard = data["components"].toBool();
    exampleIndex = savedExample(index, data["example"].toInt());
    persist();
    if (host && index)
        select(index);
    emit changed();
}
void Panels::enableWidgets() {
    componentBoard = true;
    select(0);
}
void Panels::persist() {
    const auto key = panelKey(device.id);
    settings.setValue(key + "templates", QJsonDocument(templates).toJson(QJsonDocument::Compact));
    settings.setValue(key + "interfaces", QJsonDocument(entries).toJson(QJsonDocument::Compact));
    settings.setValue(key + "current", index);
    settings.setValue(key + "example", exampleIndex);
    settings.setValue(key + "components", componentBoard);
    availability.insert(device.id, available());
    settings.sync();
    if (settings.status() != QSettings::NoError)
        fail("无法保存 HMI 配置，请检查工程目录权限。");
}
void Panels::setDevice(const Device &d) {
    release();
    dismiss();
    device = d;
    const auto key = panelKey(device.id);
    templates = QJsonDocument::fromJson(settings.value(key + "templates").toByteArray()).object();
    entries = QJsonDocument::fromJson(settings.value(key + "interfaces").toByteArray()).array();
    index = settings.value(key + "current", 0).toInt();
    if (index < 0 || index > entries.size() + 2)
        index = 0;
    componentBoard = settings.value(key + "components").toBool();
    exampleIndex = savedExample(index, settings.value(key + "example").toInt());
    availability.insert(device.id, available());
    probe.name = d.name;
    refresh({}, false, false, {}, window->palette().window().color().lightness() < 128);
    if (host && index)
        select(index);
    emit changed();
}
void Panels::refresh(const QHash<QString, Reading> &latest, bool running, bool online,
                     const QSet<int> &paused, bool night) {
    probe.refresh(device, latest, running, online, paused, night);
}
void Probe::refresh(const Device &device, const QHash<QString, Reading> &latest, bool running, bool online,
                    const QSet<int> &paused, bool night) {
    name = device.name;
    QVariantList points;
    QVariantMap byAddress, byKey, byName;
    auto unique = [](QVariantMap &map, const QString &key, const QVariantMap &v) {
        map.insert(key, map.contains(key) ? QVariant{} : QVariant(v));
    };
    for (int gi = 0; gi < device.groups.size(); gi++) {
        const auto &g = device.groups.at(gi);
        for (const auto &p : g.points) {
            auto r = latest.value(p.key);
            bool valid = r.valid && r.time > 0 && r.device == device.id;
            if (!p.unit.isEmpty() && r.display.endsWith(" " + p.unit))
                r.display.chop(p.unit.size() + 1);
            QVariantMap v{{"name", p.name},
                          {"key", p.key},
                          {"address", p.address},
                          {"slave", device.unit(g)},
                          {"fc", g.fc},
                          {"unit", p.unit},
                          {"group", g.name},
                          {"time", r.time ? clockText(r.time, true) : QString()},
                          {"raw", valid ? r.raw : QString("—")},
                          {"display", valid ? r.display : QString("—")},
                          {"value", valid ? QVariant(r.physical) : QVariant::fromValue(nullptr)},
                          {"valid", valid},
                          {"paused", paused.contains(gi)},
                          {"alarm", r.alarm}};
            points << v;
            byKey.insert(p.key, v);
            unique(byAddress, QString::number(p.address), v);
            unique(byName, p.name, v);
        }
    }
    if (this->dark == night && this->running == running && this->online == online && this->points == points)
        return;
    this->dark = night;
    this->running = running;
    this->online = online;
    this->points = std::move(points);
    this->byAddress = std::move(byAddress);
    this->byKey = std::move(byKey);
    this->byName = std::move(byName);
    emit changed();
}
QJsonObject Panels::example(int slot) {
    return bundledPanel(slot);
}
bool Panels::trusted(const QString &source) const {
    if (source.isEmpty())
        return false;
    return source == bundledPanel(1)["source"].toString() || source == bundledPanel(2)["source"].toString() ||
           settings.value("trusted/" + fingerprint({{"source", source}}), false).toBool();
}

// Publishing a design never runs its code. If the visible page changed, the operator
// reopens it via the page switcher, which follows the same trust path as local imports.
bool Panels::applyDesign(const QJsonObject &data) {
    if (!validate(data))
        return fail("QML 界面数据无效");
    auto old = projectData();
    if (old == data)
        return true;
    auto currentSource = [](const QJsonObject &state) {
        const int i = state["selected"].toInt();
        return i == 0  ? QString()
               : i > 2 ? state["interfaces"][i - 3]["source"].toString()
                       : state["templates"][QString::number(i)]["source"].toString();
    };
    auto updated = data["interfaces"].toArray();
    for (int i = 0; i < qMin(entries.size(), updated.size()); ++i)
        if (old["interfaces"][i] == updated.at(i))
            updated[i] = entries.at(i);
    entries = updated;
    templates = data["templates"].toObject();
    index = data["selected"].toInt();
    exampleIndex = savedExample(index, data["example"].toInt());
    componentBoard = data["components"].toBool();
    persist();
    if (old["selected"] != data["selected"] || currentSource(old) != currentSource(data)) {
        release();
        if (index && host)
            fail("界面已更新，请通过「切换界面」选择并加载新版本。");
    }
    emit changed();
    return settings.status() == QSettings::NoError;
}
bool Panels::launch(int choice, const QJsonObject &entry) {
    // A project can edit a copy of a built-in example. Only the bundled code is trusted by default.
    const bool imported = choice > 2 || entry["source"] != bundledPanel(choice)["source"];
    const auto trustKey = "trusted/" + fingerprint(entry);
    if (imported && !settings.value(trustKey, false).toBool()) {
        QMessageBox review(
            QMessageBox::Warning, "是否信任此 QML 界面？",
            QString("即将运行 %1。QML "
                    "可执行代码并访问本机资源，请只加载你信任的文件及依赖。\n本机将记住这份代码的授权。")
                .arg(entry["name"].toString()),
            QMessageBox::Yes | QMessageBox::Cancel, window);
        review.setTextFormat(Qt::PlainText);
        review.setDetailedText(entry["source"].toString());
        review.setDefaultButton(QMessageBox::Cancel);
        if (review.exec() != QMessageBox::Yes)
            return fail("已取消加载。可通过「切换界面」选择其他界面。");
    }
    auto next = std::make_unique<QQmlEngine>();
    next->rootContext()->setContextProperty("probe", &probe);
    QQmlComponent component(next.get());
    if (imported) {
        auto source = entry["source"].toString().toUtf8();
        auto path = entry["path"].toString();
        auto url = path.isEmpty() ? QUrl("qrc:/imported/Dashboard.qml") : QUrl::fromLocalFile(path);
        component.setData(source, url);
    } else {
        component.loadUrl(
            QUrl(choice == 1 ? "qrc:/examples/DriveConsole.qml" : "qrc:/examples/Overview.qml"));
    }
    if (!component.isReady())
        return fail(component.isError() ? component.errorString() : "HMI 只能引用本地可用的 QML 组件。");
    std::unique_ptr<QObject> root(component.beginCreate(next->rootContext()));
    auto candidate = qobject_cast<QQuickItem *>(root.get());
    if (candidate) {
        QQmlEngine::setObjectOwnership(candidate, QQmlEngine::CppOwnership);
        candidate->setParentItem(host);
        candidate->setSize(host->size());
    }
    component.completeCreate();
    if (component.isError())
        return fail(component.errorString());
    if (!candidate)
        return fail("HMI 根元素请使用 Item 或 Rectangle，不能使用 Window 或 ApplicationWindow。");
    release();
    engine = std::move(next);
    item = candidate;
    root.release();
    if (imported)
        settings.setValue(trustKey, true);
    resize();
    dismiss();
    return true;
}
void Panels::select(int choice) {
    if (choice < 0 || choice >= entries.size() + 3)
        return;
    if (!choice) {
        release();
        dismiss();
    } else {
        const auto key = QString::number(choice);
        auto entry = isExample(choice) ? templates.value(key).toObject() : entries.at(choice - 3).toObject();
        if (entry.isEmpty() && isExample(choice))
            entry = bundledPanel(choice);
        if (host && !launch(choice, entry)) {
            emit changed();
            return;
        }
        if (isExample(choice))
            templates[key] = entry;
    }
    index = choice;
    exampleIndex = savedExample(choice, exampleIndex);
    persist();
    emit changed();
}
bool Panels::readFile(const QString &path, bool replace) {
    if (device.id <= 0)
        return fail("请先选择工程。");
    if (!host)
        return fail("HMI 尚未就绪，无法加载 QML 文件。");
    QFile file(path);
    if (!path.endsWith(".qml", Qt::CaseInsensitive) || !file.open(QIODevice::ReadOnly))
        return fail("无法读取 QML 文件，请检查路径和权限。");
    auto bytes = file.readAll();
    QStringDecoder decoder(QStringDecoder::Utf8);
    QString source = decoder.decode(bytes);
    if (source.trimmed().isEmpty() || decoder.hasError() || file.error() != QFile::NoError)
        return fail("请选择有效的 UTF-8 QML 文件。");
    QFileInfo info(path);
    QJsonObject entry{{"path", info.canonicalFilePath()}, {"name", info.fileName()}, {"source", source}};
    int position = replace ? index - 3 : -1;
    for (int i = 0; i < entries.size(); ++i)
        if (entries.at(i)["path"] == entry["path"])
            position = i;
    if (position < 0)
        position = entries.size();
    if (!launch(position + 3, entry))
        return false;
    if (position == entries.size())
        entries.append(entry);
    else
        entries[position] = entry;
    index = position + 3;
    persist();
    emit changed();
    return true;
}
bool Panels::importFromFile(const QString &path) {
    return readFile(path, false);
}
void Panels::importFile() {
    const auto path = QFileDialog::getOpenFileName(window, "导入 QML 界面", exampleDir(), "QML 界面 (*.qml)");
    if (!path.isEmpty())
        importFromFile(path);
}
void Panels::reload() {
    if (!external())
        return;
    auto path = entries.at(index - 3)["path"].toString();
    if (!path.isEmpty() && QFileInfo::exists(path))
        readFile(path, true);
    else
        select(index);
}
bool Panels::reloadProject(const QJsonObject &entry) {
    if (index <= 0 || !host || !launch(index, entry))
        return false;
    if (external())
        entries[index - 3] = entry;
    else
        templates[QString::number(index)] = entry;
    persist();
    emit changed();
    return true;
}
void Panels::remove() {
    if (!external() && !entries.isEmpty())
        return;
    if (QMessageBox::question(
            window, "移除界面", "从工程移除当前界面和对应的工程副本？工程外的原文件会保留。",
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    if (external())
        entries.removeAt(index - 3);
    else if (isExample(index) || (!componentBoard && isExample(exampleIndex))) {
        // After the final import is removed, the remaining example is represented by
        // the fallback page at index zero until the user selects it again.
        templates.remove(QString::number(isExample(index) ? index : exampleIndex));
        exampleIndex = templates.isEmpty() ? 0 : templates.keys().first().toInt();
    } else {
        componentBoard = false;
        if (isExample(exampleIndex)) {
            select(exampleIndex);
            return;
        }
    }
    select(0);
}
} // namespace ps
