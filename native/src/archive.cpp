#include "archive.h"
#include "projects.h"
#include "plot.h"
#include "sheets.h"
#include "window.h"
#include <QFileDialog>
#include <QMessageBox>
#include <algorithm>

namespace ps {
namespace {
using Fields = QList<QPair<QString, QString>>;
QString historyVisibilityKey(int device) {
    return QString("history/%1/plotVisible").arg(device);
}
QString number(qint64 n) {
    return QLocale().toString(n);
}
qint64 parseTime(QString value) {
    static const QRegularExpression form(R"(^\d{4}-\d{2}-\d{2}[ T]\d{2}:\d{2}(:\d{2}(\.\d{1,3})?)?$)");
    value = value.trimmed();
    if (!form.match(value).hasMatch())
        return -1;
    auto date = QDateTime::fromString(value.replace(' ', 'T') + "+08:00", Qt::ISODateWithMs);
    return date.isValid() ? date.toMSecsSinceEpoch() : -1;
}
QStringList descriptions(const Fields &fields) {
    QStringList result;
    result.reserve(fields.size());
    for (const auto &pair : fields)
        result << pair.second;
    return result;
}
int indexOf(const Fields &fields, const QString &key) {
    for (int i = 0; i < fields.size(); ++i)
        if (fields[i].first == key)
            return i;
    return -1;
}
int findOrFirst(const Fields &fields, const QString &key) {
    return fields.isEmpty() ? -1 : qMax(0, indexOf(fields, key));
}
int findExperiment(const QList<Experiment> &list, const QString &id) {
    for (int i = 0; i < list.size(); ++i)
        if (list[i].id == id)
            return i;
    return -1;
}
} // namespace

class HistoryTable final : public QAbstractTableModel {
    SampleGrid grid;
    QStringList titles;
    bool raw = false;

    static QString physicalText(const SampleGrid::Cell &cell, const QString &unit) {
        auto value = cell.display;
        if (!unit.isEmpty() && value.endsWith(" " + unit))
            value.chop(unit.size() + 1);
        // Preserve the configured decimal places. Enum labels remain available in the tooltip.
        bool numeric = false;
        value.toDouble(&numeric);
        return numeric ? value : QString::number(cell.physical, 'g', 13);
    }

  public:
    using QAbstractTableModel::QAbstractTableModel;
    QString columnKey(int column) const {
        return column >= 0 && column < grid.columns.size() ? grid.columns.at(column).key : QString();
    }
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : grid.rows.size(); }
    int columnCount(const QModelIndex &p = {}) const override {
        return p.isValid() ? 0 : grid.columns.size();
    }
    QHash<int, QByteArray> roleNames() const override {
        return {{Qt::DisplayRole, "display"}, {Qt::UserRole, "triggered"}, {Qt::ToolTipRole, "detail"}};
    }
    QVariant headerData(int index, Qt::Orientation orientation, int role) const override {
        if (index < 0)
            return {};
        if (orientation == Qt::Vertical)
            return role == Qt::DisplayRole && index < rowCount() ? clockText(grid.rows.at(index).time, true)
                                                                 : QVariant();
        if (index >= columnCount())
            return {};
        const auto &field = grid.columns.at(index);
        if (role == Qt::ToolTipRole)
            return field.name + " · " + field.source;
        if (role != Qt::DisplayRole)
            return {};
        auto label = titles.at(index);
        if (!raw && !field.unit.isEmpty())
            label += " (" + field.unit + ")";
        return label;
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() >= rowCount() || index.column() >= columnCount())
            return {};
        const auto &row = grid.rows.at(index.row());
        const auto cell = row.cells.constFind(index.column());
        if (role == Qt::UserRole)
            return cell != row.cells.cend() && !cell->alarm.isEmpty();
        if (role != Qt::DisplayRole && role != Qt::ToolTipRole)
            return {};
        if (cell == row.cells.cend())
            return role == Qt::DisplayRole ? QStringLiteral("—") : QStringLiteral("此时刻未采样");
        const auto &field = grid.columns.at(index.column());
        if (role == Qt::ToolTipRole) {
            auto tip = field.name + " · " + field.source + "\n原始值 " + cell->raw + "  ·  物理值 " +
                       (cell->valid ? cell->display : "无效") + "\n原始字 " + cell->words;
            if (!cell->alarm.isEmpty())
                tip += "\n告警 " + cell->alarm;
            return "<qt>" + tip.toHtmlEscaped().replace("\n", "<br>") + "</qt>";
        }
        if (raw && !cell->raw.isEmpty())
            return cell->raw;
        return cell->valid ? physicalText(*cell, field.unit) : QStringLiteral("无效");
    }
    QVariantMap sampleAt(int row) const {
        if (columnCount() != 1 || row < 0 || row >= rowCount())
            return {};
        const auto &sample = grid.rows.at(row);
        const auto cell = sample.cells.constFind(0);
        if (cell == sample.cells.cend())
            return {};
        const auto &point = grid.columns.constFirst();
        return {{"time", clockText(sample.time, true)},
                {"name", point.name},
                {"source", point.source},
                {"raw", cell->raw},
                {"physical", cell->valid ? cell->display : QStringLiteral("无效")},
                {"words", cell->words},
                {"alarm", cell->alarm}};
    }
    void setRaw(bool enabled) {
        raw = enabled;
        if (!rowCount() || !columnCount())
            return;
        emit headerDataChanged(Qt::Horizontal, 0, columnCount() - 1);
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1), {Qt::DisplayRole});
    }
    void display(SampleGrid next) {
        beginResetModel();
        grid = std::move(next);
        titles.clear();
        QHash<QString, int> counts;
        for (const auto &field : std::as_const(grid.columns))
            ++counts[field.name];
        QHash<QString, int> seen;
        for (const auto &field : std::as_const(grid.columns)) {
            auto label = field.name.isEmpty() ? field.source : field.name;
            if (counts.value(field.name) > 1)
                label += " · " + QString::number(++seen[field.name]);
            titles << label;
        }
        endResetModel();
    }
};

Archive::Archive(Window *window)
    : QObject(window), w(window), model(new HistoryTable(this)), selection(new SampleSelection(model)) {
    connect(model, &QAbstractItemModel::modelReset, this, &Archive::currentSampleChanged);
    connect(selection, &QItemSelectionModel::currentChanged, this, &Archive::currentSampleChanged);
    connect(selection, &QItemSelectionModel::selectionChanged, this, &Archive::currentSampleChanged);
    setRecent(60);
}
QVariantMap Archive::currentSample() const {
    return model->sampleAt(selection->hasSelection() ? selection->currentIndex().row() : 0);
}
QAbstractItemModel *Archive::rows() const {
    return model;
}
bool Archive::hasData() const {
    return model->rowCount() > 0;
}
QStringList Archive::fields() const {
    QStringList titles;
    for (const auto &field : available)
        titles << field.description();
    return titles;
}
QVariantList Archive::pointOptions() const {
    QVariantList points;
    points.reserve(available.size());
    for (int i = 0; i < available.size(); ++i) {
        const auto &field = available.at(i);
        points << QVariantMap{{"fieldIndex", i},
                              {"name", field.name},
                              {"source", field.source},
                              {"latest", clockText(field.latest, true)}};
    }
    return points;
}
int Archive::fieldIndex(const QString &key) const {
    return fieldIndices.value(key, -1);
}
QVariantList Archive::selectedFields() const {
    QVariantList result;
    result.reserve(selectedKeys.size());
    for (const auto &key : selectedKeys) {
        const auto index = fieldIndex(key);
        if (index >= 0)
            result << index;
    }
    return result;
}
QStringList Archive::primaryFields() const {
    return descriptions(first);
}
QStringList Archive::secondaryFields() const {
    return descriptions(second);
}
Plot *Archive::historyPlot() const {
    return chart;
}
QJsonObject Archive::historyView() const {
    QJsonObject view{{"points", QJsonArray::fromStringList(selectedKeys)},
                     {"raw", useRaw},
                     {"plotVisible", showPlot},
                     {"columnWidths", columnWidths},
                     {"minutes", minutes}};
    if (!minutes && validRange()) {
        view["begin"] = start;
        view["end"] = end;
    }
    return view;
}
void Archive::saveHistoryView() {
    w->projects->updateView("history", historyView());
}
int Archive::columnWidth(int column) const {
    const int width = columnWidths.value(model->columnKey(column)).toInt();
    return width >= 80 && width <= 16384 ? width : -1;
}
void Archive::saveColumnWidth(int column, int width) {
    const auto key = model->columnKey(column);
    if (key.isEmpty() || width < 80 || width > 16384 || width == columnWidth(column))
        return;
    columnWidths.insert(key, width);
    saveHistoryView();
}
void Archive::resetColumnWidths() {
    columnWidths = {};
    saveHistoryView();
}
void Archive::setPlotVisible(bool visible) {
    if (!w->selected || visible == showPlot)
        return;
    showPlot = visible;
    saveHistoryView();
    emit plotVisibleChanged();
}
void Archive::resetHistoryZoom() {
    if (chart)
        chart->resetView();
}
void Archive::resetComparisonZoom() {
    if (comparisonChart)
        comparisonChart->resetView();
}
void Archive::attachHistory(QObject *plot) {
    chart = qobject_cast<Plot *>(plot);
    w->projects->bindPlot(chart, "historyTicks");
    if (chart)
        chart->setLines(historyLines);
}
void Archive::attachComparison(QObject *plot) {
    comparisonChart = qobject_cast<Plot *>(plot);
    w->projects->bindPlot(comparisonChart, "comparisonTicks");
    if (comparisonChart)
        comparisonChart->setLines(comparisonLines, true);
}
void Archive::updateHistory(QList<Trace> lines) {
    historyLines = std::move(lines);
    if (chart)
        chart->setLines(historyLines);
}
void Archive::updateComparison(QList<Trace> lines) {
    comparisonLines = std::move(lines);
    if (comparisonChart)
        comparisonChart->setLines(comparisonLines, true);
}
Range Archive::range() const {
    auto a = parseTime(start), b = parseTime(end);
    if (a < 0 || b <= a)
        return {w->selected, 0, 0};
    return {w->selected, a, b};
}
bool Archive::validRange() const {
    auto r = range();
    return r.device > 0 && r.to > r.from;
}
void Archive::resetDevice() {
    // Ignore outstanding experiment callbacks that could ask a just-closed project for traces.
    ++recordVersion;
    ++fieldsVersion;
    ++comparisonVersion;
    const auto views = w->projects->viewsFor(w->selected);
    const auto view = views["history"].toObject();
    const bool visible = view["plotVisible"].toBool(QSettings(w->root + "/layout.ini", QSettings::IniFormat)
                                                        .value(historyVisibilityKey(w->selected), true)
                                                        .toBool());
    if (showPlot != visible) {
        showPlot = visible;
        emit plotVisibleChanged();
    }
    selectedKeys.clear();
    for (const auto &point : view["points"].toArray())
        if (point.isString() && !point.toString().isEmpty())
            selectedKeys << point.toString();
    selectedKeys.removeDuplicates();
    useRaw = view["raw"].toBool();
    model->setRaw(useRaw);
    columnWidths = view["columnWidths"].toObject();
    minutes = view["minutes"].toInt(60);
    start = view["begin"].toString();
    end = view["end"].toString();
    if (minutes || !validRange())
        setRecent(minutes > 0 && minutes <= 1440 ? minutes : 60);
    experimentView = views["experiments"].toObject();
    primary = secondary = firstChoice = secondChoice = -1;
    list.clear();
    entries.clear();
    options.clear();
    first.clear();
    second.clear();
    updateComparison({});
    emit recordsChanged();
    emit signalsChanged();
    storage.clear();
    invalidateHistory();
    emit periodChanged();
    emit statsChanged();
    emit deviceReset();
}
void Archive::invalidateHistory() {
    ++queryVersion;
    ++chartVersion;
    available.clear();
    fieldIndices.clear();
    emit fieldsChanged();
    model->display({});
    updateHistory({});
    loading = false;
    message = validRange() ? "请重新查询" : "请检查起止时间";
    emit previewChanged();
}
void Archive::setRecent(int duration) {
    auto now = QDateTime::currentMSecsSinceEpoch();
    minutes = duration;
    start = clockText(now - duration * 60000LL, true);
    end = clockText(now, true);
    emit periodChanged();
}
void Archive::openHistory() {
    if (minutes > 0)
        setRecent(minutes);
    query();
}
void Archive::recent(int duration) {
    if (duration <= 0 || duration > 1440)
        return;
    setRecent(duration);
    saveHistoryView();
    query();
}
void Archive::editRange(const QString &begin, const QString &until) {
    if (start == begin && end == until)
        return;
    start = begin;
    end = until;
    minutes = 0;
    emit periodChanged();
    invalidateHistory();
}
void Archive::query() {
    invalidateHistory();
    if (!validRange())
        return;
    if (!minutes)
        saveHistoryView();
    auto r = range();
    int version = queryVersion;
    loading = true;
    message = "正在查询…";
    emit previewChanged();
    w->flush();
    w->work([this, r, version] {
        try {
            auto data = w->history.sampleColumns(r);
            auto counts = w->history.stats(r);
            w->post([this, r, version, data = std::move(data), counts]() mutable {
                if (version != queryVersion || r.device != w->selected)
                    return;
                available = std::move(data);
                fieldIndices.reserve(available.size());
                for (int i = 0; i < available.size(); ++i)
                    fieldIndices.insert(available.at(i).key, i);
                // A different period can temporarily hide points. Keep the saved order intact.
                emit fieldsChanged();
                message = counts.count
                              ? number(counts.count) + " 条  ·  锁定 " + number(counts.protectedRows) + " 条"
                              : "该时段没有采样";
                plotHistory();
            });
        } catch (const std::exception &e) {
            auto error = QString::fromUtf8(e.what());
            w->post([this, version, error] {
                if (version != queryVersion)
                    return;
                loading = false;
                message = "查询失败";
                emit previewChanged();
                w->notify(error, true);
            });
        }
    });
}
void Archive::setSelectedFields(const QVariantList &indices) {
    QStringList keys;
    keys.reserve(indices.size());
    for (const auto &value : indices) {
        bool ok = false;
        const auto index = value.toInt(&ok);
        if (!ok || index < 0 || index >= available.size())
            return;
        keys << available.at(index).key;
    }
    keys.removeDuplicates();
    // The picker only knows points in this period. Preserve the slots of missing points
    // when editing a subset. Explicitly clearing the whole selection still clears all.
    if (!keys.isEmpty())
        for (int i = 0; i < selectedKeys.size(); ++i)
            if (!fieldIndices.contains(selectedKeys.at(i)))
                keys.insert(qMin(i, int(keys.size())), selectedKeys.at(i));
    if (selectedKeys == keys)
        return;
    selectedKeys = std::move(keys);
    saveHistoryView();
    plotHistory();
}
void Archive::setRaw(bool enabled) {
    if (useRaw == enabled)
        return;
    useRaw = enabled;
    model->setRaw(enabled);
    saveHistoryView();
    if (available.isEmpty())
        emit previewChanged();
    else
        plotHistory(!hasData());
}
void Archive::plotHistory(bool reloadTable) {
    const auto version = ++chartVersion;
    updateHistory({});
    if (reloadTable)
        model->display({});
    QStringList keys;
    QList<SampleGrid::Column> columns;
    for (const auto &key : std::as_const(selectedKeys)) {
        const auto index = fieldIndex(key);
        if (index >= 0) {
            keys << key;
            columns << available.at(index);
        }
    }
    loading = !keys.isEmpty();
    emit previewChanged();
    if (!loading)
        return;
    w->work([this, version, r = range(), keys, columns, reloadTable, asRaw = useRaw] {
        try {
            auto data = reloadTable ? w->history.preview(r, columns) : SampleGrid{};
            const auto traces = w->history.traces(r, keys, asRaw);
            QList<Trace> lines;
            for (const auto &key : keys) {
                Trace line = traces.value(key);
                line.color = Plot::traceColor(lines.size());
                lines << line;
            }
            w->post([this, version, lines, reloadTable, data = std::move(data)]() mutable {
                if (version != chartVersion)
                    return;
                if (reloadTable)
                    model->display(std::move(data));
                updateHistory(lines);
                loading = false;
                emit previewChanged();
            });
        } catch (const std::exception &e) {
            w->post([this, version, error = QString::fromUtf8(e.what())] {
                if (version != chartVersion)
                    return;
                loading = false;
                message = "查询失败";
                emit previewChanged();
                w->notify(error, true);
            });
        }
    });
}
void Archive::exportRange() {
    exportData(range());
}
void Archive::exportExperiment() {
    if (primary >= 0)
        exportData(list.at(primary).range);
}
void Archive::exportSheet() {
    // Capture the visible value mode and selection before the modal dialog runs its event loop.
    const bool all = !selection->hasSelection();
    auto rows = selection->cells(true, all);
    if (rows.isEmpty())
        return;
    const auto path = QFileDialog::getSaveFileName(
        w, all ? "导出采样明细预览" : "导出选区",
        "采样明细_" + QDateTime::currentDateTime().toString("yyyyMMdd_hhmmss") + ".xlsx", "Excel (*.xlsx)");
    if (path.isEmpty())
        return;
    if (!path.endsWith(".xlsx", Qt::CaseInsensitive)) {
        w->notify("请选择 XLSX 文件，避免覆盖工程文件。", true);
        return;
    }
    w->work([this, rows = std::move(rows), path] {
        sampleBook(rows, path);
        w->post([this, path, count = rows.size() - 1] {
            w->notify(QString("已导出 %1 行 · ").arg(count) + QDir::toNativeSeparators(path));
        });
    });
}
void Archive::exportData(Range r) {
    if (!r.device || r.from >= r.to)
        return;
    auto path = QFileDialog::getSaveFileName(w, "导出全部点位 · 北京时间",
                                             "ProbeStation_" + QString::number(r.device) + "_" +
                                                 QDateTime::currentDateTime().toString("yyyyMMdd_hhmmss"),
                                             "CSV (*.csv);;Excel (*.xlsx)");
    if (path.isEmpty())
        return;
    if (!path.endsWith(".xlsx", Qt::CaseInsensitive) && !path.endsWith(".csv", Qt::CaseInsensitive)) {
        w->notify("请选择 CSV 或 XLSX 文件，避免覆盖工程文件。", true);
        return;
    }
    w->flush();
    w->notify("正在导出…");
    w->work([this, r, path] {
        auto n = w->history.stats(r).count;
        if (!n)
            throw std::invalid_argument("该时段没有数据。");
        if (path.endsWith(".xlsx", Qt::CaseInsensitive))
            historyBook(w->history, r, path);
        else
            w->history.exportCsv(r, path);
        w->post([this, path, n] {
            w->notify("已导出 " + number(n) + " 条 · " + QDir::toNativeSeparators(path));
        });
    });
}

void Archive::saveExperiment(const QString &id, const QString &name, const QString &notes, bool locked) {
    Experiment e;
    int i = findExperiment(list, id);
    if (id.isEmpty()) {
        e.range = range();
        if (!validRange() || available.isEmpty()) {
            w->notify("请先查询一个有数据的时段。", true);
            return;
        }
    } else if (i >= 0) {
        e = list.at(i);
    } else {
        w->notify("实验记录已更新，请刷新后重试。", true);
        return;
    }
    e.title = name.trimmed();
    e.notes = notes;
    e.locked = locked;
    w->flush();
    w->work([this, e] {
        w->history.save(e);
        w->post([this, e] {
            w->notify("实验已保存");
            if (e.id.isEmpty())
                emit experimentSaved();
            else
                loadExperiments();
        });
    });
}
void Archive::removeExperiment() {
    if (primary < 0)
        return;
    auto e = list.at(primary);
    if (e.locked) {
        w->notify("请先解除实验锁定。", true);
        return;
    }
    if (QMessageBox::question(w, "删除实验", "确定移除实验「" + e.title + "」和备注？历史数据将保留。",
                              QMessageBox::Yes | QMessageBox::Cancel,
                              QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    w->work([this, e] {
        w->history.forget(e.id, e.range.device);
        w->post([this] { loadExperiments(); });
    });
}
void Archive::loadExperiments() {
    auto version = ++recordVersion;
    w->work([this, version] {
        auto records = w->history.experiments();
        w->post([this, version, records] {
            if (version != recordVersion)
                return;
            const auto a = primary >= 0 ? list.at(primary).id : experimentView["record"].toString();
            const auto b = secondary >= 0 ? list.at(secondary).id : experimentView["comparison"].toString();
            entries.clear();
            options = {"不叠加对比"};
            list = records;
            for (const auto &e : list) {
                auto device = w->devices.value(e.range.device).name + "  #" + QString::number(e.range.device);
                auto date = clockText(e.range.from, true);
                entries << QVariantMap{{"uid", e.id},
                                       {"title", e.title},
                                       {"device", device},
                                       {"notes", e.notes},
                                       {"period", date + "  →  " + clockText(e.range.to, true)},
                                       {"locked", e.locked}};
                options << e.title + " · " + device + " · " + date;
            }
            primary = list.isEmpty() ? -1 : qMax(0, findExperiment(list, a));
            secondary = findExperiment(list, b);
            if (primary == secondary)
                secondary = -1;
            emit recordsChanged();
            loadFields();
        });
    });
}
void Archive::saveExperimentView() {
    experimentView = {{"record", list.value(primary).id},
                      {"comparison", list.value(secondary).id},
                      {"signal", first.value(firstChoice).first},
                      {"reference", second.value(secondChoice).first}};
    w->projects->updateView("experiments", experimentView);
}
void Archive::selectRecord(int index) {
    if (index < 0 || index >= list.size())
        return;
    primary = index;
    if (primary == secondary)
        secondary = -1;
    saveExperimentView();
    emit recordsChanged();
    loadFields();
}
void Archive::compareWith(int index) {
    if (primary < 0 || index < 0 || index > list.size())
        return;
    secondary = index - 1;
    if (secondary == primary)
        secondary = -1;
    saveExperimentView();
    emit recordsChanged();
    loadFields();
}
void Archive::loadFields() {
    const auto version = ++fieldsVersion;
    ++comparisonVersion;
    auto a = firstChoice >= 0 ? first.at(firstChoice).first : experimentView["signal"].toString();
    auto b = secondChoice >= 0 ? second.at(secondChoice).first : experimentView["reference"].toString();
    first.clear();
    second.clear();
    firstChoice = secondChoice = -1;
    comparisonMessage = primary < 0 ? "从历史数据页选择时段并存为实验" : "正在加载点位…";
    updateComparison({});
    emit signalsChanged();
    if (primary < 0)
        return;
    auto x = list.at(primary).range, y = list.value(secondary).range;
    w->work([this, version, x, y, a, b] {
        auto fieldsA = w->history.signalsFor(x);
        auto fieldsB = y.device ? w->history.signalsFor(y) : Fields{};
        w->post([this, version, fieldsA, fieldsB, a, b] {
            if (version != fieldsVersion)
                return;
            first = fieldsA;
            second = fieldsB;
            firstChoice = findOrFirst(first, a);
            secondChoice = findOrFirst(second, b.isEmpty() ? first.value(firstChoice).first : b);
            plotComparison();
        });
    });
}
void Archive::selectSignal(bool other, int index) {
    if (index < 0 || index >= (other ? second : first).size())
        return;
    (other ? secondChoice : firstChoice) = index;
    saveExperimentView();
    plotComparison();
}
void Archive::plotComparison() {
    const auto version = ++comparisonVersion;
    updateComparison({});
    if (primary < 0 || firstChoice < 0 || (secondary >= 0 && secondChoice < 0)) {
        comparisonMessage = "所选实验没有可显示的采样";
        emit signalsChanged();
        return;
    }
    QList<QPair<Experiment, QString>> selections{{list.at(primary), first.at(firstChoice).first}};
    if (secondary >= 0)
        selections << qMakePair(list.at(secondary), second.at(secondChoice).first);
    comparisonMessage = "正在加载曲线…";
    emit signalsChanged();
    w->work([this, version, selections] {
        QList<Trace> lines;
        for (const auto &[e, key] : selections) {
            auto line = w->history.trace(e.range, key);
            for (auto &p : line.points)
                p.rx() -= e.range.from;
            line.title = e.title + " / " + line.title;
            line.color = Plot::traceColor(lines.size());
            lines << line;
        }
        w->post([this, version, lines] {
            if (version != comparisonVersion)
                return;
            if (lines.size() == 2 && lines[0].unit != lines[1].unit)
                comparisonMessage = "两个点位的单位不同，请选择相同单位的物理量";
            else {
                comparisonMessage.clear();
                updateComparison(lines);
            }
            emit signalsChanged();
        });
    });
}
void Archive::info() {
    int device = w->selected;
    if (!device)
        return;
    w->flush();
    w->work([this, device] {
        auto data = w->history.stats({device, 0, 253402300800000LL});
        auto path = w->history.pathFor(device);
        auto bytes = QFileInfo(path).size() + QFileInfo(path + ".wal").size();
        auto freeSpace = QStorageInfo(QFileInfo(path).absolutePath()).bytesAvailable();
        w->post([this, device, data, bytes, freeSpace, path] {
            if (device != w->selected || path != w->history.pathFor(device))
                return;
            storage = {{"path", QDir::toNativeSeparators(path)},
                       {"size", QLocale().formattedDataSize(bytes, 1)},
                       {"free", freeSpace < 0 ? QString("未知") : QLocale().formattedDataSize(freeSpace, 1)},
                       {"count", number(data.count)},
                       {"protectedRows", number(data.protectedRows)},
                       {"coverage", data.count
                                        ? clockText(data.first, true) + "  →  " + clockText(data.last, true)
                                        : "暂无采样"}};
            emit statsChanged();
        });
    });
}
void Archive::checkpoint() {
    w->flush();
    w->work([this, device = w->selected] {
        w->history.checkpoint(device);
        w->post([this] {
            w->notify("已完成数据库检查点");
            info();
        });
    });
}
void Archive::cleanup() {
    if (!validRange())
        return;
    const auto r = range();
    w->flush();
    w->work([this, r] {
        auto before = w->history.stats(r);
        w->post([this, r, before] {
            if (w->selected != r.device || r.from != range().from || r.to != range().to)
                return;
            if (!before.count || before.count == before.protectedRows) {
                w->notify("该时段没有可以清理的数据。");
                return;
            }
            auto text = w->devices.value(r.device).name + "  #" + QString::number(r.device) + "\n" +
                        clockText(r.from, true) + " → " + clockText(r.to, true) + "\n删除 " +
                        number(before.count - before.protectedRows) + " 条，保留锁定实验 " +
                        number(before.protectedRows) + " 条。\n操作不可撤销，请先核对导出文件。";
            if (QMessageBox::warning(w, "确认清理历史", text, QMessageBox::Yes | QMessageBox::Cancel,
                                     QMessageBox::Cancel) != QMessageBox::Yes)
                return;
            w->work([this, r, before] {
                auto count = w->history.clean(r, before);
                w->post([this, count, r] {
                    w->notify("清理完成 · " + number(count) + " 条");
                    if (w->selected == r.device) {
                        invalidateHistory();
                        info();
                    }
                });
            });
        });
    });
}
} // namespace ps
