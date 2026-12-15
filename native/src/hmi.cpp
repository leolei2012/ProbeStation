#include "hmi.h"
#include "window.h"
#include "board.h"
#include "panels.h"
#include <QApplication>

namespace ps {
Hmi::Hmi(Window *owner) : QObject(owner), w(owner) {
    elapsed.start();
    tick.setInterval(100);
    connect(&tick, &QTimer::timeout, this, &Hmi::refresh);
    connect(w, &Window::selectionChanged, this, &Hmi::changed);
    connect(w->board, &Board::layoutChanged, this, &Hmi::prune);
    // Removing the final HMI must not leave an armed write without any visible controls.
    connect(w->panels, &Panels::changed, this, [this] {
        if (w->selected && !w->panels->available())
            cancel(w->selected);
    });
}

QVariantMap Hmi::timers() const {
    QVariantMap result;
    for (auto it = jobs.cbegin(); it != jobs.cend(); ++it)
        if (it->device == w->selected)
            result.insert(it.key().second,
                          QVariantMap{{"state", it->state}, {"seconds", (it->remaining + 999) / 1000}});
    return result;
}
bool Hmi::report(const QString &message) {
    emit notice(message);
    return false;
}
void Hmi::publish() {
    const bool active =
        std::any_of(jobs.cbegin(), jobs.cend(), [](const Job &j) { return j.state == "running"; });
    if (active && !tick.isActive())
        tick.start();
    if (!active)
        tick.stop();
    emit changed();
}
void Hmi::prune() {
    if (w->board->editing() || jobs.isEmpty())
        return;
    pruneTimers(w->selected, w->board->projectData());
}
void Hmi::pruneTimers(int device, const QJsonObject &dashboard) {
    QSet<QString> ids;
    for (QJsonValue page : dashboard["pages"].toArray())
        for (QJsonValue tile : page["tiles"].toArray())
            if (tile["kind"] == "timer")
                ids << tile["timerId"].toString();
    if (jobs.removeIf([&](auto it) { return it->device == device && !ids.contains(it.key().second); }))
        publish();
}
void Hmi::cancel(int device, bool writesOnly) {
    bool pending = false;
    if (jobs.removeIf([&](auto it) {
            if (it->device != device || (writesOnly && !it->tile.value("writeOnFinish").toBool()))
                return false;
            pending |= it->state != "finished";
            return true;
        })) {
        publish();
        if (pending && writesOnly && !w->closing)
            emit notice(w->devices.value(device).name + " · 连接已停止，定时写入已取消");
    }
}
QString Hmi::send(const Job &job, bool validateOnly) {
    auto c = job.channel.data();
    const int id = job.device;
    if (!c || c != w->connections.value(id) || !c->running() || w->failed.contains(id) ||
        !w->devices.contains(id) || w->busy || w->closing)
        return "连接不可用，未写入";
    const auto device = w->devices.value(id);
    if (device.json() != job.profile || device.archived || device.transport == "demo")
        return "设备配置已变化或不可写，未发送";
    for (int gi = 0; gi < device.groups.size(); ++gi) {
        const auto &group = device.groups.at(gi);
        for (int pi = 0; pi < group.points.size(); ++pi) {
            const auto &point = group.points.at(pi);
            if (point.key != job.tile.value("key").toString())
                continue;
            if (!group.enabled || c->paused(gi) || (!device.slave && group.fc != 1 && group.fc != 3))
                return "点位已暂停或只读";
            const auto words = encode(point.type, job.tile.value("writeValue").toString());
            if (!words || (group.fc <= 2 && words->first() > 1))
                return "写入值无效";
            if (validateOnly)
                return {};
            return c->submit(gi, pi, *words, words->size() > 1);
        }
    }
    return "找不到绑定点位";
}
bool Hmi::command(int position, const QString &action) {
    // Only the active, saved layout can issue commands. The preview uses position -1.
    if (w->page != 1 || w->panels->current() || w->board->editing() || w->closing || !w->selected ||
        position < 0 || QApplication::activeModalWidget())
        return false;
    const auto tile = w->board->tiles().value(position).toMap();
    const auto kind = tile.value("kind").toString();
    const int id = w->selected;
    Job job;
    job.device = id;
    job.tile = tile;
    job.channel = w->connections.value(id);
    if (kind == "button" && action == "press") {
        job.profile = w->devices.value(id).json();
        const auto error = send(job, false);
        return error.isEmpty() || report(error);
    }
    if (kind != "timer")
        return false;
    const auto key = qMakePair(id, tile.value("timerId").toString());
    auto it = jobs.find(key);
    if (action == "reset") {
        jobs.remove(key);
    } else if (action == "pause" && it != jobs.end() && it->state == "running") {
        it->remaining = qMax<qint64>(1, it->deadline - elapsed.elapsed());
        it->state = "paused";
    } else if (action == "start" && (it == jobs.end() || it->state != "running")) {
        if (it != jobs.end() && it->state == "paused")
            job = it.value();
        else {
            job.remaining = tile.value("seconds").toLongLong() * 1000;
            if (tile.value("writeOnFinish").toBool())
                job.profile = w->devices.value(id).json();
        }
        if (tile.value("writeOnFinish").toBool()) {
            const auto error = send(job, true);
            if (!error.isEmpty())
                return report(error);
        }
        job.deadline = elapsed.elapsed() + job.remaining;
        job.state = "running";
        jobs.insert(key, job);
    } else {
        return false;
    }
    publish();
    return true;
}
void Hmi::refresh() {
    bool changed = false;
    QList<Job> finished;
    const auto now = elapsed.elapsed();
    for (auto &job : jobs) {
        if (job.state != "running")
            continue;
        const auto left = qMax<qint64>(0, job.deadline - now);
        changed |= (left + 999) / 1000 != (job.remaining + 999) / 1000;
        job.remaining = left;
        if (!left) {
            job.state = "finished";
            finished << job;
        }
    }
    if (changed)
        publish();
    for (const auto &job : finished) {
        if (w->closing)
            return;
        const auto title = job.tile.value("title").toString();
        auto message =
            w->devices.value(job.device).name + " · " + (title.isEmpty() ? "定时器" : title) + " · 时间到";
        if (job.tile.value("writeOnFinish").toBool()) {
            const auto error = send(job, false);
            message +=
                error.isEmpty() ? " · 已提交写入 " + job.tile.value("writeValue").toString() : " · " + error;
        }
        emit notice(message);
        QApplication::alert(w);
    }
}
} // namespace ps
