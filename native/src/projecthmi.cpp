#include "projecthmi.h"
#include "projectfolder.h"

namespace ps {
namespace {
const QString boardFormat = "probestation-board-1";
const QString qmlFormat = "probestation-qml-1";

bool folders(const QDir &root, bool create, QString &error) {
    for (const auto &name : {QString("HMI"), QString("HMI/qml"), QString("HMI/widgets")}) {
        const QFileInfo dir(root, name);
        if (dir.isSymLink() || dir.isJunction() || (dir.exists() && !dir.isDir()) ||
            (create && !dir.exists() && !root.mkpath(name))) {
            error = name + " 必须是工程内的普通目录";
            return false;
        }
    }
    return true;
}

bool readPart(const QDir &root, const QString &path, const QString &prefix, const QString &suffix,
              QSet<QString> &used, ProjectHmi::Files &files, QString &error) {
    const auto name = path.mid(prefix.size());
    if (!path.startsWith(prefix) || !name.endsWith(suffix, Qt::CaseInsensitive) ||
        !projectFolderError(name).isEmpty() || used.contains(path.toCaseFolded())) {
        error = "HMI 文件引用无效或重复 · " + path;
        return false;
    }
    const QFileInfo info(root, path);
    QFile file(info.filePath());
    if (info.isSymLink() || info.isJunction() || !info.isFile() || !file.open(QIODevice::ReadOnly)) {
        error = "找不到或无法读取工程文件 · " + path;
        return false;
    }
    const auto content = file.readAll();
    if (file.error() != QFile::NoError || content.trimmed().isEmpty()) {
        error = "HMI 文件为空或读取失败 · " + path;
        return false;
    }
    files.insert(path, content);
    used.insert(path.toCaseFolded());
    return true;
}
} // namespace

QByteArray ProjectHmi::fingerprint(const QByteArray &manifest) const {
    // Include every referenced descriptor and source, so editing any one of them externally
    // cannot be silently undone by a later autosave. Unreferenced files are not managed.
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(manifest);
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        hash.addData(QByteArrayView("\0", 1));
        hash.addData(it.key().toUtf8());
        hash.addData(QByteArrayView("\0", 1));
        hash.addData(QCryptographicHash::hash(it.value(), QCryptographicHash::Sha256));
    }
    return hash.result();
}

bool ProjectHmi::readPage(const QString &path, const QString &type, QJsonObject &page, QString &error) {
    if (!readPart(root, path, "HMI/", ".json", used, files, error))
        return false;
    page = QJsonDocument::fromJson(files.value(path)).object();
    const auto format = page.take("format").toString();
    const auto name = page["name"].toString();
    if (name.trimmed().isEmpty() || format != (type == "board" ? boardFormat : qmlFormat) ||
        (type == "board" && !page["tiles"].isArray())) {
        error = path + " · 界面 JSON 格式无效";
        return false;
    }
    QString sourcePath;
    if (type != "board") {
        sourcePath = "HMI/" + page["qml"].toString();
        if (!readPart(root, sourcePath, "HMI/qml/", ".qml", used, files, error))
            return false;
        QStringDecoder decoder(QStringDecoder::Utf8);
        const QString source = decoder.decode(files.value(sourcePath));
        if (decoder.hasError() || source.trimmed().isEmpty()) {
            error = sourcePath + " · 请使用有效的 UTF-8 QML 文件";
            return false;
        }
        page = {{"name", name}, {"source", source}};
    }
    pages.append({type, name, path, sourcePath, page});
    return true;
}

bool ProjectHmi::read(QJsonObject &index, QString &error) {
    if (!folders(root, false, error))
        return false;
    if (index["version"] == 1)
        return true; // An existing single-file Qt layout is split on the next save.
    if (index["version"] != 2) {
        error = "layout.json 版本无效";
        return false;
    }
    auto board = index["dashboard"].toObject(), qml = index["qml"].toObject();
    auto expand = [&](QJsonObject &group, const QString &field, const QString &type) {
        if (group.isEmpty())
            return true;
        if (!group[field].isArray()) {
            error = "layout.json · 界面索引无效 " + field;
            return false;
        }
        QJsonArray entries;
        for (QJsonValue value : group[field].toArray()) {
            QJsonObject item;
            if (!readPage(value.toString(), type, item, error))
                return false;
            entries.append(item);
        }
        group[field] = entries;
        return true;
    };
    if (!expand(board, "pages", "board") || !expand(qml, "interfaces", "qml"))
        return false;
    if (qml.contains("templates")) {
        if (!qml["templates"].isObject()) {
            error = "layout.json · 示例界面索引无效";
            return false;
        }
        auto templates = qml["templates"].toObject();
        for (const auto &key : templates.keys()) {
            QJsonObject item;
            if (!readPage(templates[key].toString(), "template" + key, item, error))
                return false;
            templates[key] = item;
        }
        qml["templates"] = templates;
    }
    index["dashboard"] = board;
    index["qml"] = qml;
    return true;
}

bool ProjectHmi::readSource(int selected, const QJsonObject &before, const QByteArray &expected,
                            QJsonObject &after, QByteArray &newHash, QString &error) {
    Files indexFile;
    if (!readPart(root, "layout.json", {}, ".json", used, indexFile, error))
        return false;
    const auto bytes = indexFile.value("layout.json");
    auto index = QJsonDocument::fromJson(bytes).object();
    if (!read(index, error))
        return false;
    newHash = fingerprint(bytes);
    if (newHash == expected) {
        after = before;
        return true;
    }
    // Substitute the cached source and verify the entire old index. This keeps concurrent
    // edits to a second screen protected even when that screen was normalized on import.
    int external = 3;
    for (const auto &page : pages) {
        if (page.type == "board")
            continue;
        const int slot = page.type == "qml" ? external++ : page.type.mid(8).toInt();
        if (slot != selected || page.name != before["name"].toString())
            continue;
        auto &text = files[page.qml];
        text = before["source"].toString().toUtf8();
        if (fingerprint(bytes) != expected)
            text.prepend("\xef\xbb\xbf");
        if (fingerprint(bytes) == expected) {
            after = page.data;
            return true;
        }
        break;
    }
    error = "其他界面文件或布局索引也有变化，请关闭并重新打开工程";
    return false;
}

QString ProjectHmi::allocate(QString name, const QString &prefix, const QString &extension) {
    static const QRegularExpression unsafe(R"([<>:"/\\|?*\x00-\x1f])");
    name = name.trimmed().replace(unsafe, "_").left(96);
    if (!name.isEmpty() && name.back().isHighSurrogate())
        name.chop(1);
    if (name.isEmpty())
        name = "界面";
    if (!projectFolderError(name + extension).isEmpty())
        name.prepend('_');
    for (int i = 1;; ++i) {
        auto path = prefix + name + (i == 1 ? QString() : "-" + QString::number(i)) + extension;
        const QFileInfo info(root, path);
        if (!used.contains(path.toCaseFolded()) && !info.exists() && !info.isSymLink() &&
            !info.isJunction()) {
            used.insert(path.toCaseFolded());
            return path;
        }
    }
}

QString ProjectHmi::writePage(const QJsonObject &page, const QString &type, const ProjectHmi &previous) {
    const auto name = page["name"].toString();
    const bool board = type == "board";
    QString stem = name;
    if (!board && stem.endsWith(".qml", Qt::CaseInsensitive))
        stem.chop(4);
    // Reuse the exact paths in the manifest even if the user chose their own filenames.
    const Page *prior = nullptr;
    for (const auto &candidate : previous.pages) {
        if (candidate.type != type || candidate.name != name || used.contains(candidate.json.toCaseFolded()))
            continue;
        prior = &candidate;
        if (candidate.data == page)
            break;
    }
    const auto path = prior ? prior->json : allocate(stem, "HMI/", ".json");
    used.insert(path.toCaseFolded());
    auto record = page;
    if (board) {
        record["format"] = boardFormat;
    } else {
        const auto source = prior ? prior->qml : allocate(stem, "HMI/qml/", ".qml");
        used.insert(source.toCaseFolded());
        record = {{"format", qmlFormat}, {"name", name}, {"qml", source.mid(4)}};
        const auto text = page["source"].toString();
        files[source] = prior && prior->data["source"] == text ? previous.files.value(source) : text.toUtf8();
    }
    // Preserve hand formatting when a different screen or the startup page changed.
    const auto old = previous.files.value(path);
    files[path] = !old.isEmpty() && QJsonDocument::fromJson(old).object() == record
                      ? old
                      : QJsonDocument(record).toJson();
    return path;
}

bool ProjectHmi::encode(QJsonObject &index, const ProjectHmi &previous, QString &error) {
    if (!folders(root, true, error))
        return false;
    auto board = index["dashboard"].toObject(), qml = index["qml"].toObject();
    auto split = [&](QJsonObject &group, const QString &field, const QString &type) {
        if (group.isEmpty())
            return;
        QJsonArray paths;
        for (QJsonValue value : group[field].toArray())
            paths.append(writePage(value.toObject(), type, previous));
        group[field] = paths;
    };
    split(board, "pages", "board");
    split(qml, "interfaces", "qml");
    auto templates = qml.value("templates").toObject();
    if (!templates.isEmpty()) {
        for (const auto &key : templates.keys())
            templates[key] = writePage(templates[key].toObject(), "template" + key, previous);
        qml["templates"] = templates;
    }
    index["version"] = 2;
    index["dashboard"] = board;
    index["qml"] = qml;
    return true;
}
} // namespace ps
