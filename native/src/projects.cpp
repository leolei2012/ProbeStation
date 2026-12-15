#include "projects.h"
#include "projecthmi.h"
#include "archive.h"
#include "plot.h"
#include "live.h"
#include "window.h"
#include "board.h"
#include "widgets.h"
#include "hmi.h"
#include "panels.h"
#include "editor.h"
#include "projectfolder.h"
#include <QtWidgets>

namespace ps {
namespace {
QByteArray fingerprint(const QJsonObject &data) {
    return ProjectFiles::digest(QJsonDocument(data).toJson(QJsonDocument::Compact));
}
QString absoluteName(const QString &file) {
    QFileInfo info(file);
    return info.exists() ? info.canonicalFilePath() : info.absoluteFilePath();
}
} // namespace
Projects::Projects(Window *window, const QString &root)
    : QObject(window), w(window), store(root + "/projects.ini", QSettings::IniFormat) {
}
QString Projects::prefix(int id) const {
    return "device/" + QString::number(id) + "/";
}
QString Projects::path() const {
    return fileFor(w->selected);
}
QString Projects::fileFor(int id) const {
    return store.value(prefix(id) + "file").toString();
}
QStringList Projects::recent() const {
    return store.value("recent").toStringList();
}
bool Projects::modified() const {
    return dirty.value(w->selected);
}
bool Projects::isOpen(int id) const {
    return !store.value(prefix(id) + "closed", false).toBool();
}
// The project tree can include several projects, including collapsed background
// projects. Keep its expansion state alongside the local list of open projects.
bool Projects::expanded(int id) const {
    return store.value(prefix(id) + "expanded", id == w->selected).toBool();
}
void Projects::setExpanded(int id, bool expanded) {
    if (w->devices.contains(id))
        store.setValue(prefix(id) + "expanded", expanded);
}
int Projects::pageFor(int id) const {
    return store.value(prefix(id) + "page", 0).toInt();
}
// Keep a working copy per device, including changes waiting for the next atomic layout save.
QJsonObject Projects::viewsFor(int id) const {
    return QJsonDocument::fromJson(store.value(prefix(id) + "views").toByteArray()).object();
}
void Projects::cacheViews(int id, const QJsonObject &views) {
    store.setValue(prefix(id) + "views", QJsonDocument(views).toJson(QJsonDocument::Compact));
}
void Projects::updateView(const QString &section, const QJsonObject &view) {
    if (loading || w->closing || !w->devices.contains(w->selected))
        return;
    auto views = viewsFor(w->selected);
    if (views.value(section) == view)
        return;
    views.insert(section, view);
    cacheViews(w->selected, views);
    if (!path().isEmpty())
        layoutTimer.start();
}
void Projects::bindPlot(Plot *plot, const QString &section) {
    if (!plot)
        return;
    auto restore = [this, plot, section] {
        plot->restoreTicks(viewsFor(w->selected).value(section).toObject());
    };
    restore();
    connect(w->archive, &Archive::deviceReset, plot, restore);
    connect(plot, &Plot::ticksChanged, this,
            [this, section](const QJsonObject &ticks) { updateView(section, ticks); });
}
bool Projects::bindDatabase(int id, const QString &file, const QString &uuid, QString &error) {
    const auto key = prefix(id);
    const bool known = store.value(key + "uuid").toString() == uuid;
    const bool firstUse = store.value(key + "database").toString() != uuid;
    const auto folder = QFileInfo(file).absolutePath();
    try {
        // Only the local registry can identify rows in the old shared history.
        // Never infer the owner from a name, serial port or an ID embedded in an imported file.
        if (known && !firstUse && !QFileInfo::exists(folder + "/data/history.duckdb"))
            throw std::runtime_error("工程数据库缺失，请恢复 data/history.duckdb 后重新打开");
        w->history.openProject(id, folder, uuid, known && firstUse);
        store.setValue(key + "database", uuid);
        return true;
    } catch (const std::exception &e) {
        error = QFileInfo(file).fileName() + " · " + QString::fromUtf8(e.what());
        return false;
    }
}
int Projects::restore(const QList<Device> &devices) {
    // Clean projects come from their entry and layout, even if the files changed while we were closed.
    // Keep the working copy when a previous save failed.
    QStringList errors;
    for (auto d : devices) {
        if (!fileFor(d.id).isEmpty())
            w->history.closeProject(d.id);
        if (!isOpen(d.id))
            continue;
        const auto key = prefix(d.id);
        const QString file = store.value(key + "file").toString();
        dirty[d.id] = store.value(key + "modified").toBool();
        if (!file.isEmpty() && !dirty.value(d.id)) {
            ProjectFiles state;
            QString reason;
            if (!state.read(file, reason) || state.uuid != store.value(key + "uuid").toString()) {
                errors << QFileInfo(file).fileName() + " · " + (reason.isEmpty() ? "工程编号已变更" : reason);
                continue;
            }
            state.device.id = d.id;
            if (d.json() != state.device.json() && !w->config.save(state.device, reason)) {
                errors << reason;
                continue;
            }
            d = state.device;
            w->board->setDevice(d);
            w->panels->setDevice(d);
            if (!w->board->setProjectData(state.dashboard)) {
                errors << w->board->error();
                continue;
            }
            w->panels->setProjectData(state.qml);
            state.dashboard = w->board->projectData();
            state.qml = w->panels->projectData();
            if (state.page == 1 && !w->panels->available())
                state.page = 0;
            if (!bindDatabase(d.id, file, state.uuid, reason)) {
                errors << reason;
                continue;
            }
            remember(file, state);
        } else if (!file.isEmpty()) {
            QString reason;
            if (!bindDatabase(d.id, file, store.value(key + "uuid").toString(), reason)) {
                errors << reason;
                continue;
            }
        }
        w->devices.insert(d.id, d);
    }
    if (!errors.isEmpty())
        w->notify("未恢复 · " + errors.join(" / "));
    const int active = store.value("active").toInt();
    return w->devices.contains(active) ? active : w->devices.isEmpty() ? 0 : w->devices.firstKey();
}
void Projects::attach() {
    connect(w, &Window::selectionChanged, this, &Projects::changed);
    // Coalesce signals from the same navigation or HMI operation, after all models are bound.
    layoutTimer.setSingleShot(true);
    layoutTimer.setInterval(0);
    auto schedule = [this] {
        if (!loading && !w->closing && !path().isEmpty())
            layoutTimer.start();
    };
    connect(w, &Window::pageChanged, this, schedule);
    connect(w, &Window::selectionChanged, this, schedule);
    connect(w->board, &Board::layoutChanged, this, [this, schedule] {
        if (!w->board->editing())
            schedule();
    });
    connect(w->panels, &Panels::changed, this, schedule);
    connect(&layoutTimer, &QTimer::timeout, this, &Projects::check);
}
ProjectFiles Projects::snapshot() const {
    const auto key = prefix(w->selected);
    ProjectFiles state;
    state.uuid = store.value(key + "uuid").toString();
    state.device = w->devices.value(w->selected);
    state.dashboard = w->board->projectData();
    state.qml = w->panels->projectData();
    state.page = w->page;
    state.views = viewsFor(w->selected);
    state.entryHash = store.value(key + "hash").toByteArray();
    state.pointsHash = store.value(key + "pointsHash").toByteArray();
    state.layoutHash = store.value(key + "layoutHash").toByteArray();
    return state;
}
void Projects::reloadPanel() {
    const int current = w->panels->current();
    if (current <= 0)
        return;
    if (path().isEmpty())
        return w->panels->reload();
    const auto state = snapshot();
    const auto before = current > 2 ? state.qml["interfaces"][current - 3].toObject()
                                    : state.qml["templates"][QString::number(current)].toObject();
    QFile entry(path());
    if (!entry.open(QIODevice::ReadOnly) || ProjectFiles::digest(entry.readAll()) != state.entryHash) {
        fail("工程入口已更改，请关闭并重新打开工程");
        return;
    }
    ProjectHmi files(QFileInfo(path()).dir());
    QJsonObject after;
    QByteArray hash;
    QString error;
    if (!files.readSource(current, before, state.layoutHash, after, hash, error)) {
        fail(error);
        return;
    }
    if (hash == state.layoutHash) {
        w->panels->select(current);
        return;
    }
    const auto key = prefix(w->selected);
    const bool clean = fingerprint(state.layout()) == store.value(key + "savedLayout").toByteArray();
    if (!w->panels->reloadProject(after))
        return;
    store.setValue(key + "layoutHash", hash);
    if (clean)
        store.setValue(key + "savedLayout", fingerprint(snapshot().layout()));
    check();
}
bool Projects::recordSave(int id, const ProjectFiles &state, const QString &error) {
    const auto key = prefix(id);
    const bool failed = !error.isEmpty();
    const bool changedState = failed != dirty.value(id);
    dirty[id] = failed;
    store.setValue(key + "modified", failed);
    if (!failed) {
        store.setValue(key + "hash", state.entryHash);
        store.setValue(key + "pointsHash", state.pointsHash);
        store.setValue(key + "saved", fingerprint(state.device.json()));
        if (id == w->selected) {
            store.setValue(key + "layoutHash", state.layoutHash);
            store.setValue(key + "savedLayout", fingerprint(state.layout()));
        }
        lastError.clear();
    }
    store.sync();
    if (changedState)
        emit changed();
    if (failed)
        return fail(QFileInfo(fileFor(id)).fileName() + " 自动保存失败，修改已保留在本机 · " + error);
    return true;
}
bool Projects::saveDesign(int id, const QJsonObject &dashboard, const QJsonObject &qml, Board &board,
                          Panels &panels, Widgets &widgets, QString &error) {
    if (loading || dirty.value(id) || board.editing()) {
        error = "工程正在编辑或有未保存的修改，请先在桌面处理";
        return false;
    }
    const auto file = fileFor(id);
    const auto key = prefix(id);
    const bool foreground = w->selected == id;
    if (foreground && !check()) {
        error = lastError;
        return false;
    }
    QScopedValueRollback<bool> guard(loading, true);
    ProjectFiles previous;
    previous.device = w->devices.value(id);
    previous.uuid = store.value(key + "uuid").toString();
    previous.page = foreground ? w->page : pageFor(id);
    previous.views = viewsFor(id);
    previous.entryHash = store.value(key + "hash").toByteArray();
    previous.pointsHash = store.value(key + "pointsHash").toByteArray();
    previous.layoutHash = store.value(key + "layoutHash").toByteArray();
    previous.dashboard = board.projectData();
    previous.qml = panels.projectData();
    auto next = previous;
    next.dashboard = dashboard;
    next.qml = qml;
    // The same fingerprint check and atomic file publication as desktop saves. Do not
    // change the open screen, acquisition, working copy or timers on a stale-file error.
    if (!file.isEmpty() && !next.save(file, true, error, &widgets))
        return false;
    bool boardChanged = dashboard != previous.dashboard;
    if (boardChanged && !board.setProjectData(dashboard))
        error = board.error();
    else if (!panels.applyDesign(qml))
        error = "保存 HMI 配置失败，请检查本机设置目录权限";
    if (!error.isEmpty()) {
        if (boardChanged && board.projectData() != previous.dashboard)
            board.setProjectData(previous.dashboard);
        if (panels.projectData() != previous.qml)
            panels.applyDesign(previous.qml);
        if (!file.isEmpty()) {
            previous.layoutHash = next.layoutHash;
            QString reason;
            if (previous.save(file, true, reason, &widgets))
                remember(file, previous);
            else
                error += "，工程文件回退失败 · " + reason;
        }
        return false;
    }
    if (!file.isEmpty()) {
        next.qml = panels.projectData();
        next.dashboard = board.projectData();
        remember(file, next);
    }
    if (!foreground) {
        w->panels->invalidate(id);
        if (boardChanged)
            w->hmi->pruneTimers(id, dashboard);
    } else {
        if (boardChanged && !file.isEmpty())
            board.widgets()->setProject(file);
        if (w->page == 1)
            w->refreshBoard();
    }
    w->rebuildRows();
    return true;
}
bool Projects::saveProfile(int id) {
    if (id == w->selected)
        return check();
    // MCP/REST can edit an inactive project. Never copy the foreground HMI or switch the UI.
    const auto file = fileFor(id);
    if (file.isEmpty())
        return true;
    const auto key = prefix(id);
    ProjectFiles state;
    state.uuid = store.value(key + "uuid").toString();
    state.entryHash = store.value(key + "hash").toByteArray();
    state.pointsHash = store.value(key + "pointsHash").toByteArray();
    state.device = w->devices.value(id);
    QString reason;
    if (dirty.value(id))
        reason = "请切换到该工程，核对未保存的修改或另存为";
    else if (!state.saveDevice(file, reason) && reason.isEmpty())
        reason = "无法写入工程文件";
    return recordSave(id, state, reason);
}
bool Projects::check() {
    if (w->workspaceTimer.isActive())
        w->saveWorkspace();
    layoutTimer.stop();
    if (loading || !w->devices.contains(w->selected) || path().isEmpty())
        return true;
    const int id = w->selected;
    const auto key = prefix(id);
    auto state = snapshot();
    store.setValue(key + "page", state.page);
    const bool configChanged = fingerprint(state.device.json()) != store.value(key + "saved").toByteArray();
    const bool layoutChanged = fingerprint(state.layout()) != store.value(key + "savedLayout").toByteArray();
    if (!configChanged && !layoutChanged && !modified())
        return true;
    QString reason;
    // Commit the entry and layout together when point keys and HMI bindings change.
    if (state.dashboard.isEmpty())
        reason = w->board->error().isEmpty() ? "无法读取 HMI 布局" : w->board->error();
    else if ((configChanged || layoutChanged) &&
             !state.save(path(), !configChanged, reason, w->board->widgets()) && reason.isEmpty())
        reason = "无法写入工程文件";
    return recordSave(id, state, reason);
}
bool Projects::fail(QString reason) {
    lastError = reason;
    w->notify(reason);
    return false;
}
void Projects::remember(const QString &file, const ProjectFiles &state) {
    const auto id = state.device.id;
    const auto key = prefix(id);
    cacheViews(id, state.views);
    store.setValue(key + "file", file);
    store.setValue(key + "uuid", state.uuid);
    store.setValue(key + "hash", state.entryHash);
    store.setValue(key + "pointsHash", state.pointsHash);
    store.setValue(key + "layoutHash", state.layoutHash);
    store.setValue(key + "page", state.page);
    store.setValue(key + "saved", fingerprint(state.device.json()));
    store.setValue(key + "savedLayout", fingerprint(state.layout()));
    store.setValue(key + "closed", false);
    store.setValue(key + "modified", false);
    store.setValue("ids/" + state.uuid, id);
    dirty[id] = false;
    if (w->selected != id)
        return;
    w->rebuildRows();
    auto files = recent();
    files.removeAll(file);
    files.prepend(file);
    store.setValue("recent", files.mid(0, 12));
    store.sync();
    emit changed();
}
QString Projects::chooseEntry(const QString &name, bool saveAs) {
    auto base = store.value("parent").toString();
    if (saveAs && !path().isEmpty())
        base = QDir::cleanPath(QFileInfo(path()).dir().absoluteFilePath(".."));
    const auto folder = chooseProjectFolder(w, name, base, saveAs);
    if (folder.isEmpty())
        return {};
    store.setValue("parent", QFileInfo(folder).absolutePath());
    return QDir(folder).filePath(QFileInfo(folder).fileName() + ".psproj");
}
void Projects::create(Device profile, bool configure) {
    if (w->busy || w->closing)
        return;
    const auto entry = chooseEntry(profile.name, false);
    if (entry.isEmpty())
        return;
    profile.name = QFileInfo(entry).completeBaseName();
    if (configure && !editDevice(w, profile))
        return;
    ProjectFiles state;
    state.device = profile;
    QString error = profile.validate();
    if (!error.isEmpty() || !state.create(entry, error, &w->history)) {
        QMessageBox::warning(w, "新建工程失败", error);
        return;
    }
    if (!openFile(entry))
        QMessageBox::warning(w, "工程已创建，未能打开", entry + "\n" + lastError);
}
void Projects::open() {
    const auto files = QFileDialog::getOpenFileNames(w, "打开工程", {}, "ProbeStation 工程 (*.psproj)");
    for (const auto &file : files)
        if (!openFile(file) && !lastError.isEmpty())
            QMessageBox::warning(w, "工程未打开", QFileInfo(file).fileName() + "\n" + lastError);
}
bool Window::openProject(const QString &path) {
    return projects->openFile(path);
}
bool Projects::openFile(QString file) {
    lastError.clear();
    if (!w->board || w->busy || w->closing)
        return fail("请先完成当前操作");
    file = absoluteName(file);
    if (!file.endsWith(".psproj", Qt::CaseInsensitive))
        return fail("请选择 .psproj 工程");
    ProjectFiles state;
    QString error;
    if (!state.read(file, error))
        return fail(error);
    auto &profile = state.device;
    const int id = store.value("ids/" + state.uuid).toInt();
    if (id > 0 && w->devices.contains(id)) {
        const auto key = prefix(id);
        if (store.value(key + "file").toString().compare(file, Qt::CaseInsensitive))
            return fail("同一编号的工程已从其他目录打开。请先关闭原工程，或使用工程另存为创建独立副本。");
        if (store.value(key + "hash").toByteArray() != state.entryHash ||
            store.value(key + "pointsHash").toByteArray() != state.pointsHash ||
            store.value(key + "layoutHash").toByteArray() != state.layoutHash)
            return fail("此工程已打开，文件内容有变化。请核对本地修改并关闭该工程后重新打开。");
        if (!w->choose(id))
            return false;
        return true;
    }
    if (!w->finishDraft())
        return false;
    // Reuse the local device ID only for a previously registered project UUID.
    profile.id = 0;
    Device before;
    if (id > 0) {
        for (auto &d : w->config.devices(error))
            if (d.id == id) {
                before = d;
                profile.id = id;
                break;
            }
        if (!error.isEmpty())
            return fail(error);
    }
    if (!w->config.save(profile, error))
        return fail(error);
    w->drainStorage();
    auto rollback = [&] {
        if (before.id)
            w->config.save(before, error);
        else
            w->config.remove(profile.id, error);
    };
    if (!bindDatabase(profile.id, file, state.uuid, error)) {
        const auto why = error;
        rollback();
        return fail(why);
    }
    check();
    const int previous = w->selected;
    QScopedValueRollback<bool> guard(loading, true);
    // Bind the file's view preferences before selecting the device or activating a page.
    const auto oldViews = viewsFor(profile.id);
    cacheViews(profile.id, state.views);
    w->devices[profile.id] = profile;
    w->populate(profile.id, 0);
    if (!w->board->setProjectData(state.dashboard)) {
        auto why = w->board->error();
        cacheViews(profile.id, oldViews);
        w->devices.remove(profile.id);
        w->drainStorage();
        w->history.closeProject(profile.id);
        rollback();
        w->populate(previous);
        return fail(why);
    }
    w->board->widgets()->setProject(file);
    w->panels->setProjectData(state.qml);
    w->go(state.page);
    state.dashboard = w->board->projectData();
    state.qml = w->panels->projectData();
    state.page = w->page;
    remember(file, state);
    return true;
}
bool Projects::save(bool saveAs) {
    if (!w->selected)
        return fail("请先新建或打开工程");
    if (w->board->editing())
        return fail("请先保存或取消 HMI 编辑");
    QString target = path();
    if (saveAs || target.isEmpty()) {
        const QString name =
            target.isEmpty() ? w->deviceName() : QFileInfo(target).completeBaseName() + " 副本";
        target = chooseEntry(name, true);
        if (target.isEmpty())
            return false;
    }
    if (saveFile(target))
        return true;
    QMessageBox::warning(w, "保存失败", lastError);
    return false;
}
bool Projects::saveFile(QString target) {
    if (w->workspaceTimer.isActive())
        w->saveWorkspace();
    lastError.clear();
    if (!w->selected || !w->board || w->board->editing())
        return fail("请先选择工程并结束 HMI 编辑");
    target = absoluteName(target);
    if (!target.endsWith(".psproj", Qt::CaseInsensitive))
        return fail("工程扩展名应为 .psproj");
    const bool same = path().compare(target, Qt::CaseInsensitive) == 0;
    auto state = snapshot();
    // Also carry forward preferences from a local profile on its first explicit save.
    state.views.insert("live", w->liveData->viewState());
    state.views.insert("history", w->archive->historyView());
    if (!w->isFullScreen() && !w->normalCurveHeight)
        state.views.insert("workspace", w->workspaceView());
    if (state.dashboard.isEmpty())
        return fail("无法读取当前 HMI 布局，请核对本机数据目录");
    QString error;
    if (same) {
        if (!state.save(target, false, error, w->board->widgets()))
            return fail(error);
    } else {
        w->drainStorage();
        if (!state.create(target, error, &w->history, w->board->widgets()) ||
            !bindDatabase(state.device.id, target, state.uuid, error))
            return fail(error);
        w->hmi->cancel(w->selected);
        const auto previous = store.value(prefix(w->selected) + "uuid").toString();
        if (!previous.isEmpty())
            store.remove("ids/" + previous);
    }
    w->board->widgets()->setProject(target);
    remember(absoluteName(target), state);
    if (!same && w->page == 4)
        w->archive->info();
    if (!same && w->page == 3)
        w->loadExperiments();
    w->notify("已保存 " + QDir::toNativeSeparators(target));
    return true;
}
bool Projects::prepareExit() {
    if (!w->board)
        return true;
    if (!w->finishDraft() || !check())
        return false;
    store.setValue("active", w->selected);
    for (int id : w->devices.keys()) {
        if (!dirty.value(id))
            continue;
        // Only a failed save requires bringing a background project back to the foreground.
        w->selectDevice(id);
        if (!check())
            return false;
    }
    store.sync();
    return true;
}
void Projects::closeCurrent() {
    int id = w->selected;
    if (!id || w->busy || !w->finishDraft() || !check())
        return;
    if (w->running() && QMessageBox::question(
                            w, "关闭工程", "将停止 " + w->deviceName() + " 的采集或监听，其他工程继续运行。",
                            QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok)
        return;
    if (path().isEmpty()) {
        // Local demo/import profiles have no entry yet. Make them reopenable via Recent Projects.
        QDir local(QDir(w->root).filePath("projects"));
        if (!local.mkpath(".")) {
            fail("无法创建本机工程目录，请使用工程另存为");
            return;
        }
        auto name = w->deviceName();
        if (!projectFolderError(name).isEmpty())
            name = "工程";
        const auto base = name;
        for (int n = 2; local.exists(name); ++n)
            name = base + "-" + QString::number(n);
        if (!saveFile(local.filePath(name + "/" + name + ".psproj")))
            return;
    }
    if (w->running())
        w->toggleDevice(id);
    if (w->connections.contains(id))
        return;
    if (w->isFullScreen())
        w->toggleFullScreen();
    w->drainStorage();
    w->hmi->cancel(id);
    w->history.closeProject(id);
    store.setValue(prefix(id) + "closed", true);
    store.sync();
    dirty.remove(id);
    w->latest.remove(id);
    w->series.remove(id);
    w->logs.remove(id);
    w->states.remove(id);
    w->failed.remove(id);
    w->devices.remove(id);
    w->order.removeAll(id);
    w->populate(w->order.value(0));
    w->notify("已关闭工程，历史数据保留在工程文件夹");
}
} // namespace ps
