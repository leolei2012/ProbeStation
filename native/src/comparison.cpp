#include "archive.h"
#include "plot.h"
#include "projects.h"
#include "window.h"
#include <algorithm>

namespace ps {
namespace {
using Column = SampleGrid::Column;
using Columns = QList<Column>;
QString pointId(const Column &field) {
    // A renamed signal is still the same point, but a change of unit needs its own axis.
    return QString::fromUtf8(QJsonDocument(QJsonArray{field.key, field.unit}).toJson(QJsonDocument::Compact));
}
QString label(const Column &field) {
    return field.unit.isEmpty() ? field.name : field.name + " (" + field.unit + ")";
}
QStringList descriptions(const Columns &fields) {
    QStringList result;
    for (const auto &field : fields)
        result << label(field) + " · " + field.source;
    return result;
}
int indexOf(const Columns &fields, const QString &id) {
    for (int i = 0; i < fields.size(); ++i)
        if (pointId(fields[i]) == id)
            return i;
    return -1;
}
} // namespace

void Archive::loadExperiments() {
    const auto version = ++recordVersion;
    w->work([this, version] {
        auto records = w->history.experiments();
        w->post([this, version, records] {
            if (version != recordVersion)
                return;
            QHash<QString, int> positions;
            entries.clear();
            list = records;
            for (const auto &e : list) {
                positions.insert(e.id, entries.size());
                auto device = w->devices.value(e.range.device).name + "  #" + QString::number(e.range.device);
                entries << QVariantMap{
                    {"uid", e.id},
                    {"title", e.title},
                    {"device", device},
                    {"notes", e.notes},
                    {"locked", e.locked},
                    {"period", clockText(e.range.from, true) + "  →  " + clockText(e.range.to, true)}};
            }
            members.clear();
            for (const auto &id : experimentView["records"].toArray()) {
                const int i = positions.value(id.toString(), -1);
                if (i >= 0 && !members.contains(i))
                    members << i;
            }
            if (members.isEmpty() && !list.isEmpty())
                members << positions.value(experimentView["record"].toString(), 0);
            primary = members.value(0, -1);
            paired = members.size() == 2 && experimentView["paired"].toBool();
            emit recordsChanged();
            loadFields();
        });
    });
}
void Archive::saveExperimentView() {
    if (!members.isEmpty()) {
        QJsonArray ids;
        for (const auto i : members)
            ids.append(list.at(i).id);
        experimentView["records"] = ids;
        experimentView["paired"] = paired;
    }
    w->projects->updateView("experiments", experimentView);
}
void Archive::setComparisonVisible(bool visible) {
    if (!w->selected || comparisonVisible() == visible)
        return;
    experimentView["visible"] = visible;
    saveExperimentView();
    emit comparisonVisibleChanged();
}
QColor Archive::comparisonColor(int index) const {
    return Plot::traceColor(index);
}
QVariantList Archive::comparedRecords() const {
    QVariantList rows;
    for (int i : members)
        rows << i;
    return rows;
}
void Archive::changeMembers(QList<int> selection) {
    if (selection.isEmpty() || selection == members)
        return;
    members = std::move(selection);
    primary = members.first();
    paired = false;
    experimentView.remove("pairA");
    experimentView.remove("pairB");
    saveExperimentView();
    loadFields();
}
void Archive::selectRecord(int index) {
    if (index < 0 || index >= list.size() || index == primary)
        return;
    auto rows = members;
    if (rows.contains(index))
        rows.swapItemsAt(0, rows.indexOf(index));
    else
        rows[0] = index;
    changeMembers(rows);
}
void Archive::toggleComparison(int index) {
    if (primary < 0 || index < 0 || index >= list.size() || index == primary)
        return;
    auto rows = members;
    if (!rows.removeOne(index))
        rows.append(index);
    changeMembers(rows);
    setComparisonVisible(true);
}
void Archive::clearComparisons() {
    if (primary >= 0)
        changeMembers({primary});
}
void Archive::loadFields() {
    const auto version = ++fieldsVersion;
    ++comparisonVersion;
    recordFields.clear();
    combined.clear();
    pointChoices.clear();
    pointIds.clear();
    second.clear();
    firstChoice = secondChoice = -1;
    clearGraphs(primary < 0 ? "请先从历史数据中保存实验" : "正在读取实验点位…");
    emit comparisonSelectionChanged();
    emit comparisonFieldsChanged();
    emit alignmentChanged();
    emit signalsChanged();
    if (primary < 0)
        return;
    QList<Range> ranges;
    for (int i : members)
        ranges << list.at(i).range;
    w->work([this, version, ranges] {
        QList<Columns> fields;
        try {
            for (const auto &range : ranges)
                fields.append(w->history.sampleColumns(range));
        } catch (const std::exception &ex) {
            w->post([this, version, message = QString::fromUtf8(ex.what())] {
                if (version == fieldsVersion)
                    clearGraphs("点位读取失败 · " + message);
            });
            return;
        }
        w->post([this, version, fields] {
            if (version != fieldsVersion)
                return;
            recordFields = fields;
            // Include partial matches, with coverage, instead of dropping an entire graph.
            QHash<QString, int> coverage;
            for (const auto &columns : fields)
                for (const auto &field : columns)
                    if (++coverage[pointId(field)] == 1)
                        combined << field;
            std::stable_sort(combined.begin(), combined.end(), [&coverage](const auto &a, const auto &b) {
                return coverage.value(pointId(a)) > coverage.value(pointId(b));
            });
            for (const auto &field : std::as_const(combined)) {
                const int count = coverage.value(pointId(field));
                pointChoices << QVariantMap{
                    {"fieldIndex", pointChoices.size()},
                    {"name", label(field)},
                    {"source", field.source},
                    {"latest", QString("%1/%2 次实验").arg(count).arg(members.size())}};
            }
            if (experimentView.contains("points")) {
                for (const auto &item : experimentView["points"].toArray())
                    pointIds << item.toString();
            } else if (!combined.isEmpty()) {
                pointIds << pointId(combined.first());
            }
            if (members.size() != 2 || fields.first().isEmpty() || fields.last().isEmpty())
                paired = false;
            else {
                firstChoice = indexOf(fields.first(), experimentView["pairA"].toString());
                if (firstChoice < 0)
                    firstChoice = qMax(0, indexOf(fields.first(), pointIds.value(0)));
                rebuildPair(experimentView["pairB"].toString());
            }
            emit comparisonFieldsChanged();
            plotComparison();
        });
    });
}
QVariantList Archive::selectedComparisonFields() const {
    QVariantList indices;
    const QSet<QString> selected(pointIds.cbegin(), pointIds.cend());
    for (int i = 0; i < combined.size(); ++i)
        if (selected.contains(pointId(combined.at(i))))
            indices << i;
    return indices;
}
void Archive::setComparisonFields(const QVariantList &indices) {
    if (combined.isEmpty() || paired)
        return;
    QStringList ids;
    for (const auto &i : indices) {
        bool ok;
        const int index = i.toInt(&ok);
        if (ok && index >= 0 && index < combined.size())
            ids << pointId(combined.at(index));
    }
    ids.removeDuplicates();
    pointIds = ids;
    experimentView["points"] = QJsonArray::fromStringList(pointIds);
    saveExperimentView();
    plotComparison();
}
QStringList Archive::primaryFields() const {
    return recordFields.size() == 2 ? descriptions(recordFields.first()) : QStringList{};
}
QStringList Archive::secondaryFields() const {
    return descriptions(second);
}
void Archive::setManualPair(bool enabled) {
    if (enabled == paired || recordFields.size() != 2 || firstChoice < 0 || recordFields.last().isEmpty())
        return;
    paired = enabled;
    if (paired && !experimentView.contains("pairA")) {
        firstChoice = qMax(0, indexOf(recordFields.first(), pointIds.value(0)));
        rebuildPair({});
    }
    saveExperimentView();
    plotComparison();
}
void Archive::rebuildPair(const QString &reference) {
    const auto &a = recordFields.first().at(firstChoice);
    second.clear();
    for (const auto &b : recordFields.last())
        if (b.unit == a.unit)
            second << b;
    secondChoice = indexOf(second, reference.isEmpty() ? pointId(a) : reference);
}
void Archive::selectSignal(bool other, int index) {
    if (!paired || recordFields.size() != 2 || index < 0 ||
        index >= (other ? second.size() : recordFields.first().size()))
        return;
    if (other)
        secondChoice = index;
    else {
        firstChoice = index;
        rebuildPair({});
    }
    experimentView["pairA"] = pointId(recordFields.first().at(firstChoice));
    experimentView["pairB"] = secondChoice >= 0 ? pointId(second.at(secondChoice)) : QString();
    saveExperimentView();
    plotComparison();
}

void Archive::clearGraphs(const QString &status) {
    graphs.clear();
    cards.clear();
    lineCount = 0;
    comparisonMessage = status;
    emit plotsChanged();
}
void Archive::plotComparison() {
    const auto version = ++comparisonVersion;
    Columns fields;
    if (paired) {
        if (firstChoice >= 0 && secondChoice >= 0)
            fields << recordFields.first().at(firstChoice);
    } else {
        for (const auto &i : selectedComparisonFields())
            fields << combined.at(i.toInt());
    }
    if (fields.isEmpty()) {
        clearGraphs(combined.isEmpty() ? "所选实验没有采样数据"
                    : paired           ? (second.isEmpty() ? "实验 2 没有同单位点位，请更换实验 1 的点位"
                                                           : "请为实验 2 选择同单位点位")
                                       : "点击「选择点位」勾选要查看的曲线");
        emit signalsChanged();
        return;
    }
    clearGraphs("正在加载曲线…");
    emit signalsChanged();
    QList<Experiment> selected;
    for (const auto index : members)
        selected << list.at(index);
    const Column other = paired ? second.at(secondChoice) : Column{};
    // Coalesce checks made in quick succession. Each experiment needs only one batch query.
    QTimer::singleShot(75, this, [this, version, selected, fields, other, pair = paired] {
        if (version != comparisonVersion)
            return;
        w->work([this, version, selected, fields, other, pair] {
            QList<ComparisonGraph> result;
            QStringList keys;
            for (const auto &field : fields) {
                result.append({field, {}, {}});
                keys << field.key;
            }
            keys.removeDuplicates();
            try {
                for (int i = 0; i < selected.size(); ++i) {
                    const auto &e = selected.at(i);
                    const bool useOther = pair && i == 1;
                    const auto traces = w->history.traces(e.range, useOther ? QStringList{other.key} : keys);
                    for (auto &graph : result) {
                        auto line = traces.value(useOther ? other.key : graph.field.key);
                        if (line.unit != graph.field.unit || line.points.isEmpty())
                            continue;
                        line.title = QString::number(i + 1) + " · " + e.title;
                        line.color = Plot::traceColor(i);
                        graph.lines.insert(i, line);
                    }
                }
            } catch (const std::exception &ex) {
                w->post([this, version, message = QString::fromUtf8(ex.what())] {
                    if (version == comparisonVersion)
                        clearGraphs("曲线加载失败 · " + message);
                });
                return;
            }
            w->post([this, version, result, other, pair] {
                if (version != comparisonVersion)
                    return;
                graphs = result;
                comparisonMessage.clear();
                for (const auto &graph : result) {
                    lineCount += graph.lines.size();
                    const auto &f = graph.field;
                    const QString title = pair ? f.name + " / " + label(other) : label(f);
                    cards << QVariantMap{{"title", title},
                                         {"source", pair ? QString() : f.source},
                                         {"count", graph.lines.size()}};
                }
                emit plotsChanged();
            });
        });
    });
}
void Archive::attachComparison(QObject *object, int index) {
    auto plot = qobject_cast<Plot *>(object);
    if (!plot || index < 0 || index >= graphs.size())
        return;
    auto &graph = graphs[index];
    graph.plot = plot;
    connect(plot, &Plot::inspected, this, [this, plot](double ms) {
        for (const auto &other : std::as_const(graphs))
            if (other.plot && other.plot != plot)
                other.plot->followTime(ms);
    });
    w->projects->bindPlot(plot, "comparisonTicks/" + pointId(graph.field));
    drawComparison(graph);
}
void Archive::resetComparisonZoom() {
    for (const auto &g : std::as_const(graphs)) {
        if (g.plot)
            g.plot->resetView();
        else
            w->projects->updateView("comparisonTicks/" + pointId(g.field), {});
    }
}
int Archive::timeAlignment() const {
    return qBound(0, experimentView["alignment"].toInt(), 2);
}
void Archive::setTimeAlignment(int mode) {
    if (mode < 0 || mode > 2 || mode == timeAlignment())
        return;
    experimentView["alignment"] = mode;
    refreshAlignment();
}
static QString offsetKey(int mode) {
    return mode == 1 ? "endOffsets" : "startOffsets";
}
qint64 Archive::offset(int order) const {
    if (timeAlignment() == 2)
        return 0;
    const auto &id = list.at(members.at(order)).id;
    return experimentView[offsetKey(timeAlignment())].toObject().value(id).toInteger();
}
QVariantList Archive::offsets() const {
    QVariantList result;
    for (int i = 0; i < members.size(); ++i)
        result << offset(i);
    return result;
}
void Archive::setOffset(int order, double milliseconds) {
    if (order < 0 || order >= members.size() || timeAlignment() == 2 || !qIsFinite(milliseconds) ||
        qAbs(milliseconds) > 1e13 || qRound64(milliseconds) == offset(order))
        return;
    const auto key = offsetKey(timeAlignment());
    auto values = experimentView[key].toObject();
    const auto &id = list.at(members.at(order)).id;
    if (qRound64(milliseconds))
        values[id] = qRound64(milliseconds);
    else
        values.remove(id);
    experimentView[key] = values;
    refreshAlignment();
}
bool Archive::setZeroAt(int order, double x) {
    if (order < 0 || order >= members.size() || timeAlignment() == 2 || !qIsFinite(x))
        return false;
    const auto r = list.at(members.at(order)).range;
    const auto zero = qRound64(x) - offset(order);
    const auto duration = r.to - r.from;
    if (timeAlignment() == 1 ? (zero < -duration || zero > 0) : (zero < 0 || zero > duration))
        return false;
    setOffset(order, -zero);
    return true;
}
void Archive::resetOffsets() {
    if (timeAlignment() == 2)
        return;
    experimentView.remove(offsetKey(timeAlignment()));
    refreshAlignment();
}
void Archive::refreshAlignment() {
    saveExperimentView();
    emit alignmentChanged();
    for (auto &graph : graphs)
        if (graph.plot)
            drawComparison(graph);
}
void Archive::drawComparison(ComparisonGraph &graph) {
    // Calculate an identical time span on every axis, even for missing or sparse signals.
    // Offset only display copies. Changing the alignment never re-queries or writes history.
    qint64 first = std::numeric_limits<qint64>::max(), last = std::numeric_limits<qint64>::min();
    QList<Trace> lines;
    for (int i = 0; i < members.size(); ++i) {
        const auto range = list.at(members.at(i)).range;
        const auto origin = timeAlignment() == 2 ? 0 : timeAlignment() == 1 ? range.to : range.from;
        const auto shift = offset(i) - origin;
        first = qMin(first, range.from + shift);
        last = qMax(last, range.to + shift);
        if (!graph.lines.contains(i))
            continue;
        auto line = graph.lines.value(i);
        if (shift)
            for (auto &point : line.points)
                point.rx() += shift;
        lines << line;
    }
    graph.plot->setLines(std::move(lines), timeAlignment() != 2, false, 0, {first, last});
}
} // namespace ps
