#include "widgets.h"
#include <QtWidgets>
#include <QQmlContext>
#include <QQmlComponent>

namespace ps {
namespace {
bool validDirectory(const QString &path) {
    QFileInfo info(path);
    return !info.isSymLink() && !info.isJunction() && (!info.exists() || info.isDir());
}
QByteArray contents(const QString &path) {
    if (path.isEmpty())
        return {};
    QFile file(path);
    if (!file.open(QFile::ReadOnly))
        return {};
    const auto source = file.readAll();
    return file.error() == QFileDevice::NoError ? source : QByteArray();
}
QString trustKey(const QByteArray &source) {
    return "widgets/" + QCryptographicHash::hash(source, QCryptographicHash::Sha256).toHex();
}
QUrl sourceUrl(const QByteArray &source) {
    return QUrl("qrc:/custom/" + trustKey(source) + ".qml");
}
} // namespace
Widgets::Widgets(QString root, QWidget *parent)
    : QObject(parent), window(parent), location(QCoreApplication::applicationDirPath() + "/widgets"),
      personal(root + "/widgets"), preferences(root + "/interfaces.ini", QSettings::IniFormat) {
    scan();
}
void Widgets::setProject(const QString &entry) {
    const QString folder = entry.isEmpty() ? QString() : QFileInfo(entry).absolutePath();
    // A manual save can migrate files into HMI/widgets without changing the entry path.
    project = folder;
    scan();
}

bool Widgets::copyUsed(const QJsonArray &pages, const QString &folder, QString &error) const {
    QSet<QString> names;
    for (QJsonValue page : pages)
        for (QJsonValue item : page["tiles"].toArray())
            if (item["kind"] == "qml")
                names.insert(item["widget"].toString());
    if (names.isEmpty())
        return true;
    const auto dest = QDir(folder).filePath("HMI/widgets");
    if (!QDir(folder).exists() || !validDirectory(folder + "/HMI") || !validDirectory(dest) ||
        !QDir().mkpath(dest)) {
        error = "无法创建工程的 widgets 目录，请检查目录和权限";
        return false;
    }

    // Copy only the files referenced by the saved layouts. The project owns its copies,
    // including locally edited versions. Never replace one with a newer installed file.
    for (const QString &name : names) {
        if (!name.endsWith(".qml", Qt::CaseInsensitive) || name.contains('/') || name.contains('\\') ||
            name.contains(':') || name.contains(QChar::Null)) {
            error = "无效的小组件文件名";
            return false;
        }
        const QFileInfo target(QDir(dest), name);
        if (target.isSymLink() || (target.exists() && !target.isFile())) {
            error = "请检查工程中的小组件文件 " + name;
            return false;
        }
        if (target.exists())
            continue;
        const QFileInfo source(files.value(name));
        if (!source.isFile() || source.isSymLink() || !QFile::copy(source.filePath(), target.filePath())) {
            error = "无法复制小组件 " + name + "，请检查源文件和工程目录权限";
            return false;
        }
    }
    return true;
}

bool Widgets::saveUsed(const QVariantList &pages, QString &error) {
    if (project.isEmpty())
        return true;
    if (!copyUsed(QJsonArray::fromVariantList(pages), project, error))
        return false;
    scan();
    return true;
}
void Widgets::scan() {
    files.clear();
    QStringList folders{location, personal};
    if (!project.isEmpty()) {
        // A v1 Qt project may still own custom widget files at the root until its first save.
        if (validDirectory(project + "/widgets"))
            folders.prepend(project + "/widgets");
        if (validDirectory(project + "/HMI") && validDirectory(project + "/HMI/widgets"))
            folders.prepend(project + "/HMI/widgets");
    }
    for (const auto &folder : folders) {
        const QDir dir(folder);
        for (const auto &file : dir.entryInfoList({"*.qml"}, QDir::Files | QDir::Readable | QDir::NoSymLinks))
            if (!files.contains(file.fileName()))
                files.insert(file.fileName(), file.absoluteFilePath());
    }
    emit changed();
}
void Widgets::browse() {
    auto folder = project + "/HMI/widgets";
    if (project.isEmpty() || !validDirectory(project + "/HMI") || !validDirectory(folder) ||
        !QDir(folder).exists())
        folder = location;
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}
bool Widgets::isTrusted(const QString &name) const {
    return files.contains(name) && trusted(name, contents(files.value(name)));
}
bool Widgets::trusted(const QString &name, const QByteArray &source) const {
    return !source.isEmpty() &&
           (contents(":/widgets/" + name) == source || preferences.value(trustKey(source), false).toBool());
}
bool Widgets::approve(const QString &path, const QByteArray &source) {
    if (source.trimmed().isEmpty())
        return false;
    if (trusted(QFileInfo(path).fileName(), source))
        return true;
    QMessageBox prompt(QMessageBox::Warning, "信任此 QML 小组件？",
                       "即将加载 " + QDir::toNativeSeparators(path) +
                           "\nQML 可执行代码并访问本机资源，请仅运行来源可信且已检查的文件。"
                           "\n本机将记住此版本的授权。",
                       QMessageBox::Yes | QMessageBox::Cancel, window);
    prompt.setTextFormat(Qt::PlainText);
    prompt.setDefaultButton(QMessageBox::Cancel);
    if (prompt.exec() != QMessageBox::Yes)
        return false;
    preferences.setValue(trustKey(source), true);
    preferences.sync();
    return true;
}
bool Widgets::trust(const QString &name) {
    const auto path = files.value(name);
    return approve(path, contents(path));
}
QString Widgets::importFile() {
    const auto path = QFileDialog::getOpenFileName(window, "导入 QML 小组件", location, "QML 小组件 (*.qml)");
    if (path.isEmpty())
        return {};
    const auto source = contents(path);
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text = decoder.decode(source);
    if (text.trimmed().isEmpty() || decoder.hasError() || !path.endsWith(".qml", Qt::CaseInsensitive)) {
        QMessageBox::warning(window, "导入失败", "请选择有效的 UTF-8 QML 文件。");
        return {};
    }
    if (!approve(path, source))
        return {};
    QQmlComponent check(&engine);
    check.setData(source, sourceUrl(source));
    if (!check.isReady()) {
        QMessageBox::warning(window, "导入失败",
                             check.isError() ? check.errorString() : "请使用本机可用的 QML 模块");
        return {};
    }
    const QFileInfo info(path);
    scan();
    auto name = info.fileName();
    int suffix = 1;
    // Resolve collisions without replacing a component already bound in another project.
    while (files.contains(name)) {
        if (contents(files.value(name)) == source)
            return name;
        name = info.completeBaseName() + "-" + QString::number(++suffix) + ".qml";
    }
    for (const auto &directory : {location, personal}) {
        if (!QDir().mkpath(directory))
            continue;
        QFile output(QDir(directory).filePath(name));
        if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            continue;
        if (output.write(source) != source.size() || !output.flush()) {
            output.remove();
            continue;
        }
        output.close();
        scan();
        return name;
    }
    QMessageBox::warning(window, "导入失败", "无法写入小组件目录，请检查目录权限。");
    return {};
}
void Widgets::clear(QQuickItem *host) {
    if (host)
        qDeleteAll(host->childItems());
}
QString Widgets::mount(QQuickItem *host, const QString &name, QObject *data) {
    if (!host || !data)
        return "组件未就绪";
    clear(host);
    const auto source = contents(files.value(name));
    if (source.trimmed().isEmpty())
        return "找不到小组件 " + name;
    if (!trusted(name, source))
        return "untrusted";
    auto context = std::make_unique<QQmlContext>(engine.rootContext());
    context->setContextProperty("tileData", data);
    QQmlComponent component(&engine);
    component.setData(source, sourceUrl(source));
    if (!component.isReady())
        return component.isError() ? component.errorString() : "请使用本机可用的 QML 模块";
    std::unique_ptr<QObject> root(component.beginCreate(context.get()));
    auto item = qobject_cast<QQuickItem *>(root.get());
    if (item) {
        QQmlEngine::setObjectOwnership(item, QQmlEngine::CppOwnership);
        item->setParent(host);
        item->setParentItem(host);
        item->setSize(host->size());
    }
    component.completeCreate();
    if (component.isError())
        return component.errorString();
    if (!item)
        return "根元素请使用 Item 或 Rectangle";
    context.release()->setParent(item);
    root.release();
    auto resize = [item, host] { item->setSize(host->size()); };
    connect(host, &QQuickItem::widthChanged, item, resize);
    connect(host, &QQuickItem::heightChanged, item, resize);
    resize();
    return {};
}
} // namespace ps
