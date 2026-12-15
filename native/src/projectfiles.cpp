#include "projectfiles.h"
#include "projecthmi.h"
#include "history.h"
#include "widgets.h"
#include "board.h"
#include "panels.h"

namespace ps {
namespace {
const QStringList pages{"live", "dashboard", "history", "experiments", "storage", "firmware"};
const QString layoutName = "layout.json";
const QString pointsName = "points.json";

bool readBytes(const QString &path, QByteArray &bytes, QString &error) {
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        bytes = file.readAll();
        if (file.error() == QFile::NoError)
            return true;
    }
    error = QFileInfo(path).fileName() + " · " + file.errorString();
    return false;
}
bool readJson(const QString &path, QJsonObject &obj, QByteArray &hash, QString &error) {
    QByteArray bytes;
    if (!readBytes(path, bytes, error))
        return false;
    QJsonParseError problem;
    auto doc = QJsonDocument::fromJson(bytes, &problem);
    if (!doc.isObject()) {
        error = QFileInfo(path).fileName() + " · JSON 格式错误";
        return false;
    }
    hash = ProjectFiles::digest(bytes);
    obj = doc.object();
    return true;
}
bool writeBytes(const QString &path, const QByteArray &bytes, QString &error) {
    QSaveFile output(path);
    if (output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size() && output.commit())
        return true;
    error = QFileInfo(path).fileName() + " · " + output.errorString();
    return false;
}
bool unchanged(const QString &file, const QByteArray &expected, QByteArray &bytes, QString &error) {
    const QFileInfo info(file);
    if (!info.isSymLink() && !info.isJunction()) {
        if (!info.exists() && expected.isEmpty())
            return true;
        if (info.exists() && readBytes(file, bytes, error) && ProjectFiles::digest(bytes) == expected)
            return true;
    }
    error = info.fileName() + " 已在外部更改或移除，请重新打开工程或另存为。";
    return false;
}
// Write the index last. Restore the previous bytes on failure, including an entry
// changed by Ctrl+S. Only touch files explicitly named by the old or the new index.
bool publish(const QDir &root, const QStringList &order, const ProjectHmi::Files &before,
             const ProjectHmi::Files &after, QString &error) {
    QStringList changed;
    for (const auto &relative : order) {
        const auto old = before.value(relative);
        const auto next = after.value(relative);
        if (old == next)
            continue;
        const auto path = root.filePath(relative);
        QByteArray bytes;
        if (unchanged(path, before.contains(relative) ? ProjectFiles::digest(old) : QByteArray(), bytes,
                      error) &&
            writeBytes(path, next, error)) {
            changed.prepend(relative);
            continue;
        }
        for (const auto &written : changed) {
            const auto target = root.filePath(written);
            QString reason;
            if (!unchanged(target, ProjectFiles::digest(after.value(written)), bytes, reason) ||
                (before.contains(written) ? !writeBytes(target, before.value(written), reason)
                                          : !QFile::remove(target)))
                error += " · 未能还原 " + written;
        }
        return false;
    }
    // Retire only obsolete, unmodified project copies. Never sweep the HMI directory.
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        if (after.contains(it.key()) || !it.key().startsWith("HMI/"))
            continue;
        const auto path = root.filePath(it.key());
        QString ignored;
        QByteArray bytes;
        if (unchanged(path, ProjectFiles::digest(it.value()), bytes, ignored))
            QFile::remove(path);
    }
    return true;
}
} // namespace

QByteArray ProjectFiles::digest(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}
QJsonObject ProjectFiles::layout() const {
    QJsonObject data{
        {"format", "probestation-layout"},          {"version", 1},           {"projectId", uuid},
        {"startupPage", pages.value(page, "live")}, {"dashboard", dashboard}, {"qml", qml}};
    if (!views.isEmpty())
        data.insert("views", views);
    return data;
}
// The connection and point table share the same conflict detection and rollback path,
// including edits to an inactive project through the API.
bool ProjectFiles::stageDevice(const QString &entry, bool layoutOnly, Files &before, Files &after,
                               QString &error) const {
    const QFileInfo file(entry);
    const auto name = file.fileName();
    QByteArray oldEntry, oldPoints;
    if (!unchanged(entry, entryHash, oldEntry, error))
        return false;
    if (!pointsHash.isEmpty() && !unchanged(file.dir().filePath(pointsName), pointsHash, oldPoints, error))
        return false;
    if (layoutOnly)
        return true;
    if (!oldEntry.isEmpty())
        before.insert(name, oldEntry);
    if (!oldPoints.isEmpty())
        before.insert(pointsName, oldPoints);
    auto profile = device.json();
    const QJsonObject points{{"format", "probestation-points"},
                             {"version", 1},
                             {"projectId", uuid},
                             {"groups", profile.take("groups")}};
    const QJsonObject project{{"format", "probestation-project"},
                              {"version", 3},
                              {"projectId", uuid},
                              {"layout", layoutName},
                              {"points", pointsName},
                              {"device", profile}};
    // Preserve manual formatting when updating only the other file.
    after.insert(name, QJsonDocument::fromJson(oldEntry).object() == project
                           ? oldEntry
                           : QJsonDocument(project).toJson());
    after.insert(pointsName, QJsonDocument::fromJson(oldPoints).object() == points
                                 ? oldPoints
                                 : QJsonDocument(points).toJson());
    return true;
}
void ProjectFiles::rememberDevice(const QString &entry, const Files &files) {
    entryHash = digest(files.value(QFileInfo(entry).fileName()));
    pointsHash = digest(files.value(pointsName));
}
bool ProjectFiles::read(const QString &entry, QString &error) {
    *this = {};
    QJsonObject data;
    if (!readJson(entry, data, entryHash, error))
        return false;
    const QUuid id(data["projectId"].toString());
    const auto version = data["version"].toInt();
    if (id.isNull() || data["format"] != "probestation-project" || (version != 2 && version != 3) ||
        !data["device"].isObject() || data["layout"] != layoutName) {
        error = "工程格式无效，请打开工程文件夹中的 .psproj 文件";
        return false;
    }
    uuid = id.toString(QUuid::WithoutBraces);
    auto profile = data["device"].toObject();
    if (version == 3) {
        const QFileInfo file(QFileInfo(entry).dir(), pointsName);
        if (data["points"] != pointsName || profile.contains("groups") || file.isSymLink() ||
            file.isJunction() || !file.isFile()) {
            error = "工程点位文件缺失或引用无效，请检查同目录的 points.json";
            return false;
        }
        QJsonObject points;
        if (!readJson(file.filePath(), points, pointsHash, error))
            return false;
        if (points["format"] != "probestation-points" || points["version"] != 1 ||
            QUuid(points["projectId"].toString()) != id || !points["groups"].isArray()) {
            error = "points.json 格式或工程编号不匹配";
            return false;
        }
        for (const QJsonValue group : points["groups"].toArray()) {
            if (!group["points"].isArray()) {
                error = "points.json 中的分组缺少点位列表";
                return false;
            }
            for (const QJsonValue point : group["points"].toArray()) {
                if (point["key"].toString().trimmed().isEmpty()) {
                    error = "points.json 中的点位缺少唯一标识 key";
                    return false;
                }
            }
        }
        profile.insert("groups", points.value("groups"));
    }
    device = Device::parse(profile);
    device.id = 0;
    error = device.validate();
    if (!error.isEmpty())
        return false;
    const QFileInfo sidecar(QFileInfo(entry).dir(), layoutName);
    if (sidecar.isSymLink() || sidecar.isJunction()) {
        error = "布局文件必须位于工程目录内";
        return false;
    }
    // A missing layout is valid. The next layout change or explicit save recreates it.
    if (!sidecar.exists())
        return true;
    QByteArray manifest;
    if (!readBytes(sidecar.filePath(), manifest, error))
        return false;
    data = QJsonDocument::fromJson(manifest).object();
    if (data["format"] != "probestation-layout" || QUuid(data["projectId"].toString()) != id ||
        !data["dashboard"].isObject() || !data["qml"].isObject()) {
        error = "layout.json 格式或工程编号不匹配，请检查同目录的布局文件";
        return false;
    }
    ProjectHmi hmi(sidecar.dir());
    if (!hmi.read(data, error))
        return false;
    layoutHash = hmi.fingerprint(manifest);
    dashboard = data["dashboard"].toObject();
    qml = data["qml"].toObject();
    if (!Board::validateProject(device, dashboard, error))
        return false;
    if (!Panels::validate(qml)) {
        error = "layout.json 中的 QML 界面格式无效";
        return false;
    }
    views = data["views"].toObject();
    page = qMax(0, int(pages.indexOf(data["startupPage"].toString())));
    return true;
}

bool ProjectFiles::create(const QString &entry, QString &error, History *storage, Widgets *widgets) {
    const QDir folder = QFileInfo(entry).dir();
    if (folder.exists()) {
        error = "工程目录已存在，请选择新的工程名称";
        return false;
    }
    // Publish the entry, layout and database together, including when saving a copy.
    QTemporaryDir staging(QDir::cleanPath(folder.absoluteFilePath("../.probestation-XXXXXX")));
    if (!staging.isValid()) {
        error = staging.errorString();
        return false;
    }
    uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    entryHash.clear();
    pointsHash.clear();
    layoutHash.clear();
    if (!save(staging.filePath(QFileInfo(entry).fileName()), false, error, widgets))
        return false;
    if (storage) {
        try {
            storage->createProject(device.id, staging.path(), uuid);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
            return false;
        }
    }
    if (!QDir().rename(staging.path(), folder.absolutePath())) {
        error = "无法创建工程目录，请检查目录权限及同名工程";
        return false;
    }
    staging.setAutoRemove(false);
    return true;
}

bool ProjectFiles::saveDevice(const QString &entry, QString &error) {
    Files before, after;
    const QFileInfo file(entry);
    if (entryHash.isEmpty() || !stageDevice(entry, false, before, after, error) ||
        !publish(file.dir(), {pointsName, file.fileName()}, before, after, error))
        return false;
    rememberDevice(entry, after);
    return true;
}
bool ProjectFiles::save(const QString &entry, bool layoutOnly, QString &error, Widgets *widgets) {
    error.clear();
    const QFileInfo file(entry);
    const auto root = file.dir();
    const QFileInfo view(root, layoutName);
    ProjectHmi previous(root), next(root);
    QByteArray oldLayout;
    Files oldDevice, newDevice;
    if (!stageDevice(entry, layoutOnly, oldDevice, newDevice, error))
        return false;
    if (view.isSymLink() || view.isJunction() || view.exists() != !layoutHash.isEmpty()) {
        error = "layout.json 已在外部更改或移除，请重新打开工程或另存为。";
        return false;
    }
    if (view.exists()) {
        if (!readBytes(view.filePath(), oldLayout, error))
            return false;
        auto original = QJsonDocument::fromJson(oldLayout).object();
        if (!previous.read(original, error))
            return false;
        if (previous.fingerprint(oldLayout) != layoutHash) {
            error = "layout.json 或 HMI 文件已在外部更改，请重新打开工程或另存为。";
            return false;
        }
    }
    if (!Board::validateProject(device, dashboard, error))
        return false;
    if (!Panels::validate(qml)) {
        error = "QML 界面配置无效";
        return false;
    }
    auto index = layout();
    if (!next.encode(index, previous, error))
        return false;
    if (widgets && !widgets->copyUsed(dashboard.value("pages").toArray(), root.absolutePath(), error))
        return false;
    const auto manifest =
        QJsonDocument::fromJson(oldLayout).object() == index ? oldLayout : QJsonDocument(index).toJson();
    const auto nextHash = next.fingerprint(manifest);
    auto order = next.files.keys();
    if (!layoutOnly) {
        order << pointsName << file.fileName();
        previous.files.insert(oldDevice);
        next.files.insert(newDevice);
    }
    order << layoutName;
    if (!oldLayout.isEmpty())
        previous.files.insert(layoutName, oldLayout);
    next.files.insert(layoutName, manifest);
    if (!publish(root, order, previous.files, next.files, error))
        return false;
    if (!layoutOnly)
        rememberDevice(entry, newDevice);
    layoutHash = nextHash;
    return true;
}
} // namespace ps
