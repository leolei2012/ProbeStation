#include "live.h"
#include "projects.h"
#include "window.h"
#include "editor.h"
#include "plot.h"
#include <QApplication>
#include <QClipboard>

namespace ps {
namespace {
QString liveKey(int device, const QString &key) {
    return "live/" + QString::number(device) + "/" + key;
}
QString foldKey(const Group &group) {
    if (!group.points.isEmpty())
        return group.points.first().key;
    return QString("empty:%1/%2/%3/%4").arg(group.unit).arg(group.fc).arg(group.start).arg(group.name);
}
QString groupDetail(const Group &group, int unit, qsizetype matches) {
    auto count = QString::number(group.points.size());
    if (matches != group.points.size())
        count.prepend(QString::number(matches) + '/');
    return QString("FC%1   ·   站 %2   ·   %3 个点位").arg(group.fc).arg(unit).arg(count);
}
} // namespace

Live::Live(Window *window) : QAbstractListModel(window), w(window) {
    clock.start();
    flashTimer.setSingleShot(true);
    connect(&flashTimer, &QTimer::timeout, this, [this] { updateReadings(false); });
}

int Live::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : int(visibleRows.size());
}
QHash<int, QByteArray> Live::roleNames() const {
    return {{KindHeader, "kindHeader"},
            {GroupIndex, "groupIndex"},
            {PointKey, "pointKey"},
            {RowName, "rowName"},
            {GroupDetail, "groupDetail"},
            {LastSample, "lastSample"},
            {Folded, "folded"},
            {CanPause, "canPause"},
            {Paused, "paused"},
            {EnabledGroup, "enabledGroup"},
            {PointAddress, "pointAddress"},
            {DecimalAddress, "decimalAddress"},
            {DataType, "dataType"},
            {RawText, "rawText"},
            {DisplayText, "displayText"},
            {AlarmText, "alarmLabel"},
            {WarningCount, "warningCount"},
            {Fresh, "fresh"},
            {Flash, "flash"},
            {CurveIndex, "curveIndex"},
            {CanWrite, "canWrite"}};
}

QVariant Live::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= visibleRows.size())
        return {};
    const auto row = visibleRows.at(index.row());
    const auto &g = profile.groups.at(row.group);
    const auto &s = sections.at(row.group);
    const bool header = row.point < 0;
    switch (role) {
    case KindHeader:
        return header;
    case GroupIndex:
        return row.group;
    case RowName:
        return header ? g.name : g.points.at(row.point).name;
    case GroupDetail:
        if (!header)
            return QString();
        return s.matches.size() == g.points.size() ? s.detail : groupDetail(g, profile.unit(g), s.matches.size());
    case LastSample:
        return header && s.last ? clockText(s.last) : QString("—");
    case Folded:
        return folded.contains(row.group);
    case CanPause:
        return s.pausable;
    case Paused:
        return s.paused;
    case EnabledGroup:
        return g.enabled;
    case WarningCount:
        return s.warnings;
    case Fresh:
        return s.fresh;
    case CanWrite:
        return !header && s.writable;
    case Flash:
        return !header && s.values.at(row.point).flashEnd != 0;
    case CurveIndex:
        return header ? -1 : int(curves.indexOf(g.points.at(row.point).key));
    default:
        break;
    }
    if (header)
        return QString();
    const auto &p = g.points.at(row.point);
    const auto &v = s.values.at(row.point);
    switch (role) {
    case PointKey:
        return p.key;
    case PointAddress:
        return hex(p.address);
    case DecimalAddress:
        return QString::number(p.address);
    case DataType:
        return p.type;
    case RawText:
        return v.raw.isEmpty() ? QString("—") : v.raw;
    case DisplayText:
        return v.display.isEmpty() ? QString("—") : v.display;
    case AlarmText:
        return v.warning;
    default:
        return {};
    }
}

void Live::selectDevice() {
    flashTimer.stop();
    beginResetModel();
    profile = w->devices.value(w->selected);
    sections.clear();
    byKey.clear();
    folded.clear();
    const auto view = w->projects->viewsFor(profile.id)["live"].toObject();
    seconds = view["windowSeconds"].toInt(defaultWindowSeconds);
    if (seconds <= 0)
        seconds = defaultWindowSeconds;
    filter = view["filter"].toString();
    alarmsOnly = view["onlyAlarms"].toBool();
    selectedOnly = view["onlySelected"].toBool();
    QSettings settings(w->root + "/layout.ini", QSettings::IniFormat);
    raw = view["raw"].toBool(settings.value("live/raw", false).toBool());
    const auto path = liveKey(profile.id, "curves");
    const bool visible =
        view["plotVisible"].toBool(settings.value(liveKey(profile.id, "plotVisible"), true).toBool());
    curves.clear();
    for (int i = 0; i < profile.groups.size(); ++i) {
        const auto &g = profile.groups.at(i);
        Section s;
        s.detail = groupDetail(g, profile.unit(g), g.points.size());
        s.values.resize(g.points.size());
        sections << std::move(s);
        for (int j = 0; j < g.points.size(); ++j) {
            const auto &key = g.points.at(j).key;
            byKey.insert(key, {i, j});
            if (curves.isEmpty())
                curves << key;
        }
    }
    for (const auto &item : view["folded"].toArray()) {
        const auto key = item.toString();
        if (byKey.contains(key))
            folded.insert(byKey.value(key).group);
        else if (key.startsWith("empty:"))
            for (int i = 0; i < profile.groups.size(); ++i)
                if (foldKey(profile.groups.at(i)) == key)
                    folded.insert(i);
    }
    if (view["points"].isArray() || settings.contains(path)) {
        const auto saved = view["points"].isArray() ? view["points"].toVariant().toStringList()
                                                    : settings.value(path).toStringList();
        QStringList kept;
        for (const auto &key : saved)
            if (byKey.contains(key))
                kept << key;
        kept.removeDuplicates();
        curves = kept;
    }
    updateReadings(true);
    rebuildRows();
    endResetModel();
    if (visible != showPlot) {
        showPlot = visible;
        emit plotVisibleChanged();
    }
    emit filterChanged();
    emit foldChanged();
    emit curvesChanged();
    emit deviceReset();
    updatePlot(true);
}

void Live::rebuildRows() {
    visibleRows.clear();
    const auto needle = filter.trimmed();
    QSet<QString> selected;
    if (selectedOnly)
        selected = QSet<QString>(curves.cbegin(), curves.cend());
    for (int i = 0; i < profile.groups.size(); ++i) {
        const auto &g = profile.groups.at(i);
        auto &s = sections[i];
        s.matches.clear();
        if (alarmsOnly && !s.warnings)
            continue;
        const bool matchGroup = needle.isEmpty() || g.name.contains(needle, Qt::CaseInsensitive) ||
                                s.detail.contains(needle, Qt::CaseInsensitive);
        for (int j = 0; j < g.points.size(); ++j) {
            if (alarmsOnly && s.values.at(j).warning.isEmpty())
                continue;
            const auto &p = g.points.at(j);
            if (selectedOnly && !selected.contains(p.key))
                continue;
            if (!matchGroup && !p.name.contains(needle, Qt::CaseInsensitive) &&
                !hex(p.address).contains(needle, Qt::CaseInsensitive) &&
                !QString::number(p.address).contains(needle))
                continue;
            s.matches << j;
        }
        if (s.matches.isEmpty() && !(matchGroup && g.points.isEmpty() && !alarmsOnly && !selectedOnly))
            continue;
        visibleRows << Row{i, -1};
        if (!folded.contains(i))
            for (int j : std::as_const(s.matches))
                visibleRows << Row{i, j};
    }
}

void Live::resetRows() {
    beginResetModel();
    rebuildRows();
    endResetModel();
    emit foldChanged();
}
void Live::applyFilters() {
    folded.clear();
    resetRows();
    saveView();
    emit filterChanged();
}
void Live::setFilterText(QString text) {
    if (filter == text)
        return;
    filter = std::move(text);
    applyFilters();
}
void Live::setOnlyAlarms(bool on) {
    if (on == alarmsOnly)
        return;
    alarmsOnly = on;
    applyFilters();
}
void Live::setOnlySelected(bool on) {
    if (on == selectedOnly)
        return;
    selectedOnly = on;
    applyFilters();
}
void Live::showAlarms() {
    filter.clear();
    selectedOnly = false;
    alarmsOnly = !alerts.isEmpty();
    applyFilters();
}
bool Live::allFolded() const {
    return !visibleRows.isEmpty() && std::all_of(visibleRows.cbegin(), visibleRows.cend(), [this](Row r) {
        return r.point < 0 && folded.contains(r.group);
    });
}
void Live::fold(int group) {
    if (group < 0 || group >= sections.size())
        return;
    // Preserve the header and the current scroll position. A full reset jumps to the first group.
    const auto at = std::lower_bound(visibleRows.cbegin(), visibleRows.cend(), group,
                                     [](Row row, int target) { return row.group < target; });
    if (at == visibleRows.cend() || at->group != group)
        return;
    const int header = int(at - visibleRows.cbegin());
    const auto &matches = sections.at(group).matches;
    const int count = int(matches.size());
    if (folded.remove(group)) {
        if (count > 0) {
            beginInsertRows({}, header + 1, header + count);
            visibleRows.insert(header + 1, count, Row{group, -1});
            for (int i = 0; i < count; ++i)
                visibleRows[header + 1 + i].point = matches.at(i);
            endInsertRows();
        }
    } else {
        folded.insert(group);
        if (count > 0) {
            beginRemoveRows({}, header + 1, header + count);
            visibleRows.remove(header + 1, count);
            endRemoveRows();
        }
    }
    saveView();
    emit dataChanged(index(header), index(header), {Folded});
    emit foldChanged();
}
void Live::foldAll(bool closed) {
    folded.clear();
    if (closed)
        for (int i = 0; i < sections.size(); ++i)
            folded.insert(i);
    resetRows();
    saveView();
}
void Live::pauseGroup(int group, bool paused) {
    auto channel = w->connections.value(profile.id);
    if (!channel || profile.id != w->selected || profile.slave || group < 0 ||
        group >= profile.groups.size() || !profile.groups.at(group).enabled)
        return;
    if (channel->setPaused(group, paused)) {
        refresh();
        w->dirty = true;
    }
}

void Live::changed(const QList<int> &roles) {
    if (rowCount())
        emit dataChanged(index(0), index(rowCount() - 1), roles);
}
void Live::refresh() {
    updateReadings(false);
    updatePlot(false);
}
void Live::updateReadings(bool reset) {
    const auto channel = w->connections.value(profile.id);
    const auto current = w->latest.value(profile.id);
    const qint64 now = clock.elapsed();
    qint64 next = 0;
    QStringList warnings;
    bool membership = false, valuesChanged = false, stateChanged = false, timesChanged = false;
    for (int i = 0; i < sections.size(); ++i) {
        const auto &g = profile.groups.at(i);
        auto &s = sections[i];
        const bool pausable = channel && !profile.slave && g.enabled;
        const bool paused = pausable && channel->paused(i);
        const bool fresh = channel && g.enabled && channel->groupFresh(i);
        const bool writable = channel && !profile.archived && profile.transport != "demo" && g.enabled &&
                              !paused && (profile.slave || g.fc == 1 || g.fc == 3);
        stateChanged |=
            s.paused != paused || s.pausable != pausable || s.fresh != fresh || s.writable != writable;
        s.paused = paused;
        s.pausable = pausable;
        s.fresh = fresh;
        s.writable = writable;
        int before = int(warnings.size());
        qint64 last = 0;
        for (int j = 0; j < g.points.size(); ++j) {
            const auto &p = g.points.at(j);
            auto &v = s.values[j];
            auto r = current.constFind(p.key);
            if (r == current.cend()) {
                if (!v.raw.isEmpty() || !v.display.isEmpty()) {
                    membership |= !v.warning.isEmpty();
                    valuesChanged = true;
                    v = {};
                }
                continue;
            }
            last = qMax(last, r->time);
            const QString warning = fresh ? r->alarm : QString();
            if (!warning.isEmpty())
                warnings << p.name + " · " + warning;
            const bool wasLit = v.flashEnd != 0;
            if (fresh && !v.raw.isEmpty() && r->raw != v.raw)
                v.flashEnd = now + 450;
            if (!fresh || v.flashEnd <= now)
                v.flashEnd = 0;
            if (v.flashEnd && (!next || v.flashEnd < next))
                next = v.flashEnd;
            const auto display = r->valid ? r->display : QString("无效");
            membership |= v.warning.isEmpty() != warning.isEmpty();
            valuesChanged |= v.raw != r->raw || v.display != display || v.warning != warning ||
                             wasLit != (v.flashEnd != 0);
            v.raw = r->raw;
            v.display = display;
            v.warning = warning;
        }
        s.warnings = int(warnings.size()) - before;
        timesChanged |= s.last != last;
        s.last = last;
    }
    if (next)
        flashTimer.start(int(next - now));
    else
        flashTimer.stop();
    if (!reset) {
        if (alarmsOnly && membership) {
            resetRows();
        } else {
            QList<int> roles;
            if (timesChanged)
                roles << LastSample;
            if (stateChanged)
                roles << Paused << CanPause << Fresh << CanWrite;
            if (valuesChanged)
                roles << RawText << DisplayText << AlarmText << Flash << WarningCount;
            if (!roles.isEmpty())
                changed(roles);
        }
    }
    if (warnings != alerts) {
        alerts = std::move(warnings);
        emit alarmsChanged();
    }
}

Plot *Live::currentPlot() const {
    return plot;
}
void Live::attachPlot(QObject *item) {
    if (plot)
        disconnect(plot, &QQuickItem::visibleChanged, this, nullptr);
    plot = qobject_cast<Plot *>(item);
    w->projects->bindPlot(plot, "liveTicks");
    if (plot)
        connect(plot, &QQuickItem::visibleChanged, this, [this] { updatePlot(false); });
    updatePlot(true);
}
void Live::setPlotVisible(bool visible) {
    if (!profile.id || showPlot == visible)
        return;
    showPlot = visible;
    saveView();
    emit plotVisibleChanged();
}
void Live::setWindowSeconds(int value) {
    if (!profile.id || value <= 0)
        return;
    if (seconds != value) {
        seconds = value;
        saveView();
        emit curvesChanged();
    }
    // Re-selecting the current window also resumes following after a zoom or pan.
    updatePlot(true);
}
void Live::setUseRaw(bool on) {
    if (raw == on)
        return;
    raw = on;
    saveView();
    emit curvesChanged();
    updatePlot(true);
}
QColor Live::traceColor(int index) const {
    return Plot::traceColor(index);
}
void Live::toggleCurve(QString key) {
    if (!byKey.contains(key))
        return;
    if (!curves.removeOne(key))
        curves << key;
    saveCurves();
}
void Live::clearCurves() {
    curves.clear();
    saveCurves();
}
QJsonObject Live::viewState() const {
    QJsonArray collapsed;
    for (int i = 0; i < profile.groups.size(); ++i)
        if (folded.contains(i))
            collapsed.append(foldKey(profile.groups.at(i)));
    return {{"points", QJsonArray::fromStringList(curves)},
            {"raw", raw},
            {"plotVisible", showPlot},
            {"windowSeconds", seconds},
            {"onlyAlarms", alarmsOnly},
            {"onlySelected", selectedOnly},
            {"folded", collapsed},
            {"filter", filter}};
}
void Live::saveView() {
    if (profile.id && profile.id == w->selected)
        w->projects->updateView("live", viewState());
}
void Live::saveCurves() {
    saveView();
    if (selectedOnly)
        resetRows();
    else
        changed({CurveIndex});
    emit curvesChanged();
    updatePlot(true);
}
void Live::updatePlot(bool reset) {
    if (!plot)
        return;
    if (reset)
        plot->resetDataView();
    if (!showPlot || w->page != 0 || !plot->isVisible())
        return;
    QList<Trace> lines;
    const auto streams = w->series.value(profile.id);
    const qint64 span = qint64(seconds) * 1000;
    qint64 newest = 0;
    for (const auto &key : std::as_const(curves)) {
        const auto stream = streams.constFind(key);
        if (stream != streams.cend())
            newest = qMax(newest, stream->latestTime());
    }
    // A single cutoff keeps slower or paused groups from stretching the time axis.
    lines.reserve(curves.size());
    for (const auto &key : std::as_const(curves)) {
        const auto row = byKey.value(key);
        const auto &p = profile.groups.at(row.group).points.at(row.point);
        const auto stream = streams.constFind(key);
        Trace line{key, p.name, raw ? QString() : p.unit, {}, traceColor(lines.size())};
        if (stream != streams.cend())
            line.points = stream->points(newest - span, raw);
        lines << std::move(line);
    }
    plot->setLines(std::move(lines), false, true, span);
}

void Live::copyPoint(QString key, bool nameOnly) {
    const auto it = byKey.constFind(key);
    if (it == byKey.cend())
        return;
    const auto &p = profile.groups.at(it->group).points.at(it->point);
    if (nameOnly) {
        QApplication::clipboard()->setText(p.name);
        return;
    }
    const auto &v = sections.at(it->group).values.at(it->point);
    QApplication::clipboard()->setText(
        QStringList{p.name, hex(p.address), p.type, v.raw, v.display, v.warning}.join('\t'));
}

void Live::writePoint(QString key) {
    const Device d = profile;
    const auto it = byKey.constFind(key);
    if (d.id != w->selected || it == byKey.cend()) {
        w->notify("请先选择当前设备的点位");
        return;
    }
    const int gi = it->group, pi = it->point;
    QPointer<Channel> channel = w->connections.value(d.id);
    if (!channel || d.transport == "demo" || d.archived || w->busy) {
        w->notify("请先启动可写设备或从站监听");
        return;
    }
    const auto &g = d.groups.at(gi);
    const auto &p = g.points.at(pi);
    if (!d.slave && (g.fc == 2 || g.fc == 4)) {
        w->notify("该数据区只支持读取");
        return;
    }
    if (channel->paused(gi)) {
        w->notify("当前分组未启用或已暂停");
        return;
    }
    const auto view = w->projects->viewsFor(d.id)["write"].toObject();
    auto dialog = new WriteDialog(w, d, g, p, view["closeOnSuccess"].toBool(true));
    connect(this, &Live::deviceReset, dialog, &QDialog::reject);
    connect(dialog, &WriteDialog::closeOnSuccessChanged, this, [this, id = d.id](bool enabled) {
        if (w->selected == id)
            w->projects->updateView("write", {{"closeOnSuccess", enabled}});
    });
    connect(dialog, &WriteDialog::writeRequested, this,
            [this, dialog, channel, d, gi, pi](const Words &words, bool multiple) {
        if (!channel || channel != w->connections.value(d.id) || w->selected != d.id ||
            w->devices.value(d.id).json() != d.json() || w->busy || w->closing) {
            dialog->writeFinished("设备或连接已变化，未发送。", false);
            return;
        }
        // Only an accepted request owns the next reply. A local slave can emit
        // its result synchronously, so bind the dialog before calling submit.
        if (channel->hasPendingWrite()) {
            dialog->writeFinished("上一次写入正在处理", false);
            return;
        }
        writingDialog = dialog;
        writingChannel = channel;
        const auto error = channel->submit(gi, pi, words, multiple);
        if (!error.isEmpty())
            deliverWriteResult(channel, error, false);
    });
    dialog->open();
}

bool Live::deliverWriteResult(Channel *channel, const QString &message, bool ok) {
    if (writingChannel != channel)
        return false;
    auto dialog = writingDialog;
    writingDialog.clear();
    writingChannel.clear();
    if (!dialog || !dialog->isVisible())
        return false;
    dialog->writeFinished(message, ok);
    return true;
}
} // namespace ps
