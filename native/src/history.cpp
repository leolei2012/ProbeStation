#include "history.h"
#include <duckdb.h>
#include <stdexcept>

namespace ps {
namespace {
QString quoted(QString s) {
    if (s.contains(QChar(0)))
        throw std::invalid_argument("无效字符串");
    return "'" + s.replace("'", "''") + "'";
}
QString condition(Range r, QString prefix = {}) {
    if (r.device < 1 || r.to <= r.from)
        throw std::invalid_argument("请检查设备和时间范围");
    return QString("%1device=%2 AND %1ms>=%3 AND %1ms<%4").arg(prefix).arg(r.device).arg(r.from).arg(r.to);
}
const QString locked = "EXISTS(SELECT 1 FROM experiments e WHERE e.locked AND e.device=s.device AND "
                       "s.ms>=e.begin_ms AND s.ms<e.end_ms)";
class Result {
    duckdb_result result{};

  public:
    Result(duckdb_connection c, const QString &sql) {
        if (duckdb_query(c, sql.toUtf8().constData(), &result) != DuckDBSuccess) {
            QString e = QString::fromUtf8(duckdb_result_error(&result));
            duckdb_destroy_result(&result);
            throw std::runtime_error(e.toStdString());
        }
    }
    ~Result() { duckdb_destroy_result(&result); }
    Q_DISABLE_COPY(Result)
    qint64 count() { return duckdb_row_count(&result); }
    qint64 changes() { return duckdb_rows_changed(&result); }
    qint64 integer(int row, int col) { return duckdb_value_int64(&result, col, row); }
    double real(int row, int col) { return duckdb_value_double(&result, col, row); }
    QString text(int row, int col) {
        auto ptr = duckdb_value_varchar(&result, col, row);
        QString v = QString::fromUtf8(ptr);
        duckdb_free(ptr);
        return v;
    }
};
} // namespace
struct Database {
    int project = 0;
    QString file;
    duckdb_database handle = nullptr;
    duckdb_connection conn = nullptr, writer = nullptr;
    ~Database() { close(); }
    void close() {
        if (writer)
            duckdb_disconnect(&writer);
        if (conn)
            duckdb_disconnect(&conn);
        if (handle)
            duckdb_close(&handle);
    }
    explicit Database(const QString &path, const QString &uuid = {}, bool create = false);
    void copyRows(const QString &target, const QString &filter, int destination, bool newIds = false);
    int key(int id) const { return project ? 1 : id; }
    QString where(Range range, QString prefix = {}) const {
        range.device = key(range.device);
        return condition(range, prefix);
    }
    void write(const QString &sql) { Result status(writer, sql); }
    Result query(const QString &sql) { return Result(conn, sql); }
};
History::History() = default;
History::~History() = default;

Database::Database(const QString &path, const QString &uuid, bool create) : file(path) {
    auto cleanup = qScopeGuard([this] { close(); });
    if (duckdb_open(path.toUtf8().constData(), &handle) != DuckDBSuccess ||
        duckdb_connect(handle, &conn) != DuckDBSuccess || duckdb_connect(handle, &writer) != DuckDBSuccess)
        throw std::runtime_error(("无法打开数据库，请检查文件占用或目录权限 · " + path).toStdString());
    if (!uuid.isEmpty()) {
        if (create) {
            query("CREATE TABLE project_meta(project_id VARCHAR PRIMARY KEY)");
            query("INSERT INTO project_meta VALUES (" + quoted(uuid) + ")");
        } else {
            auto meta = query("SELECT project_id FROM project_meta");
            if (meta.count() != 1 || meta.text(0, 0) != uuid)
                throw std::runtime_error("数据库与工程编号不匹配，请检查 data/history.duckdb");
        }
    }
    query("CREATE TABLE IF NOT EXISTS samples(device INTEGER,ms BIGINT,point_id VARCHAR,label VARCHAR,"
          "slave INTEGER,fc INTEGER,address INTEGER,words VARCHAR,raw_text VARCHAR,raw_num "
          "DOUBLE,physical DOUBLE,"
          "display_value VARCHAR,unit_text VARCHAR,alarm VARCHAR,valid BOOLEAN,quality VARCHAR,"
          "batch_id VARCHAR)");
    query("CREATE TABLE IF NOT EXISTS experiments(id VARCHAR PRIMARY KEY,device INTEGER,begin_ms BIGINT,"
          "end_ms BIGINT,title VARCHAR,notes VARCHAR,locked BOOLEAN)");
    cleanup.dismiss();
}

void History::open(const QString &path, bool lazy) {
    localPath = path;
    if (!lazy)
        database(0);
}
QString History::pathFor(int device) const {
    auto it = projects.find(device);
    return it == projects.end() ? localPath : it->second ? it->second->file : QString();
}
Database *History::database(int device) {
    auto it = std::as_const(projects).find(device);
    if (it != projects.cend()) {
        if (!it->second)
            throw std::runtime_error("工程数据库未打开");
        return it->second.get();
    }
    QMutexLocker guard(&localMutex);
    if (!local)
        local = std::make_unique<Database>(localPath);
    return local.get();
}
QString History::localFilter() const {
    QStringList ids;
    for (const auto &[id, _] : projects)
        ids << QString::number(id);
    return ids.isEmpty() ? QString() : " WHERE device NOT IN (" + ids.join(',') + ")";
}
void History::eachStore(int device, const std::function<void(Database &, int, QString)> &visit) {
    if (device) {
        auto db = database(device);
        visit(*db, device, " WHERE device=" + QString::number(db->key(device)));
        return;
    }
    if (QFileInfo::exists(localPath))
        visit(*database(0), 0, localFilter());
    for (const auto &[id, db] : projects)
        if (db)
            visit(*db, id, " WHERE device=1");
}

// Copy only the requested rows, with no shared file handles or dependence on a machine's device IDs.
// The target is a private staging file, published only when both tables have been copied.
void Database::copyRows(const QString &target, const QString &filter, int destination, bool newIds) {
    query("ATTACH " + quoted(target) + " AS transfer_db");
    try {
        const QString replace = destination ? QString::number(destination) + " AS device" : QString();
        for (const QString &table : {QString("samples"), QString("experiments")}) {
            QString columns = replace;
            if (newIds && table == "experiments")
                columns += ", uuid()::VARCHAR AS id";
            auto projection = columns.isEmpty() ? "*" : "* REPLACE (" + columns + ")";
            query("INSERT INTO transfer_db." + table + " BY NAME SELECT " + projection + " FROM " + table +
                  filter);
        }
        query("CHECKPOINT transfer_db");
    } catch (...) {
        query("DETACH transfer_db");
        throw;
    }
    query("DETACH transfer_db");
}

static QString projectPath(const QString &folder) {
    const QDir root(folder);
    const auto data = root.filePath("data");
    const auto path = root.filePath("data/history.duckdb");
    if (!root.exists() || QFileInfo(data).isSymLink() || QFileInfo(data).isJunction() ||
        QFileInfo(path).isSymLink() || QFileInfo(path + ".wal").isSymLink())
        throw std::runtime_error("数据库必须位于工程的 data 文件夹内");
    return path;
}
void History::createProject(int source, const QString &folder, const QString &uuid) {
    const auto path = projectPath(folder);
    if (QFileInfo::exists(path) || QFileInfo::exists(path + ".wal") ||
        !QDir().mkpath(QFileInfo(path).absolutePath()))
        throw std::runtime_error("无法新建工程数据库，请检查目录权限及同名文件");
    QTemporaryDir staging(folder + "/data/.init-XXXXXX");
    if (!staging.isValid())
        throw std::runtime_error(staging.errorString().toStdString());
    const auto temp = staging.filePath("history.duckdb");
    {
        Database empty(temp, uuid, true);
    }
    if (source) {
        auto it = projects.find(source);
        // A previously closed project may be importing its pre-project local records.
        auto from = it != projects.end() ? it->second.get() : nullptr;
        if (!from && QFileInfo::exists(localPath))
            from = database(0);
        if (from)
            from->copyRows(temp, " WHERE device=" + QString::number(from->key(source)), 1,
                           from->project != 0);
    }
    if (!QFile::rename(temp, path))
        throw std::runtime_error("无法保存工程数据库");
}
void History::openProject(int device, const QString &folder, const QString &uuid, bool migrate) {
    const auto file = projectPath(folder);
    if (!QFileInfo::exists(file))
        createProject(migrate ? device : 0, folder, uuid);
    auto db = std::make_unique<Database>(file, uuid);
    db->project = device;
    projects[device] = std::move(db);
}
void History::closeProject(int device) {
    projects[device].reset();
}
void History::append(const Batch &batch) {
    if (batch.isEmpty())
        return;
    auto db = database(batch.first().device);
    duckdb_appender a = nullptr;
    auto destroy = qScopeGuard([&] {
        if (a)
            duckdb_appender_destroy(&a);
    });
    auto check = [&](duckdb_state status) {
        if (status != DuckDBSuccess) {
            auto why = a ? duckdb_appender_error(a) : nullptr;
            throw std::runtime_error(why ? why : "无法写入采样数据");
        }
    };
    db->write("BEGIN");
    try {
        check(duckdb_appender_create(db->writer, nullptr, "samples", &a));
        // Bind by name so optional metadata columns cannot shift a reading onto the wrong field.
        for (auto column :
             {"device", "ms", "point_id", "label", "slave", "fc", "address", "words", "raw_text", "raw_num",
              "physical", "display_value", "unit_text", "alarm", "valid", "quality", "batch_id"})
            check(duckdb_appender_add_column(a, column));
        auto str = [&](const QString &s) {
            auto t = s.toUtf8();
            check(duckdb_append_varchar_length(a, t.constData(), t.size()));
        };
        for (auto &v : batch) {
            if (v.device != batch.first().device && database(v.device) != db)
                throw std::invalid_argument("写入批次不能跨工程");
            check(duckdb_append_int32(a, db->key(v.device)));
            check(duckdb_append_int64(a, v.time));
            str(v.key);
            str(v.name);
            check(duckdb_append_int32(a, v.unit));
            check(duckdb_append_int32(a, v.fc));
            check(duckdb_append_int32(a, v.address));
            str(v.words);
            str(v.raw);
            if (v.valid) {
                check(duckdb_append_double(a, v.number));
                check(duckdb_append_double(a, v.physical));
            } else {
                check(duckdb_append_null(a));
                check(duckdb_append_null(a));
            }
            str(v.display);
            str(v.unitText);
            str(v.alarm);
            check(duckdb_append_bool(a, v.valid));
            str(v.quality.isEmpty() ? (v.valid ? "good" : "invalid") : v.quality);
            if (v.batchId.isEmpty())
                check(duckdb_append_null(a));
            else
                str(v.batchId);
            check(duckdb_appender_end_row(a));
        }
        check(duckdb_appender_close(a));
        db->write("COMMIT");
    } catch (...) {
        if (a)
            duckdb_appender_destroy(&a);
        db->write("ROLLBACK");
        throw;
    }
}
Coverage History::stats(Range range) {
    auto db = database(range.device);
    auto r = db->query("SELECT count(*),min(ms),max(ms),count(*) FILTER (WHERE " + locked +
                       ") FROM samples s WHERE " + db->where(range));
    return {r.integer(0, 0), r.integer(0, 1), r.integer(0, 2), r.integer(0, 3)};
}
Batch History::rows(Range range, int limit, int offset, int fc, int address, int unit, const QString &key) {
    auto db = database(range.device);
    auto filter = db->where(range);
    if (fc)
        filter += " AND fc=" + QString::number(fc);
    if (address >= 0)
        filter += " AND address=" + QString::number(address);
    if (unit)
        filter += " AND slave=" + QString::number(unit);
    if (!key.isEmpty())
        filter += " AND point_id=" + quoted(key);
    auto result =
        db->query("SELECT device,ms,point_id,label,slave,fc,address,words,raw_text,raw_num,physical,"
                  "display_value,unit_text,alarm,valid,quality,batch_id FROM samples WHERE " +
                  filter + " ORDER BY ms DESC,fc,address,slave,point_id,rowid LIMIT " +
                  QString::number(limit) + " OFFSET " + QString::number(offset));
    Batch batch;
    for (int i = 0; i < result.count(); ++i) {
        Reading r;
        r.device = range.device;
        r.time = result.integer(i, 1);
        r.key = result.text(i, 2);
        r.name = result.text(i, 3);
        r.unit = result.integer(i, 4);
        r.fc = result.integer(i, 5);
        r.address = result.integer(i, 6);
        r.words = result.text(i, 7);
        r.raw = result.text(i, 8);
        r.number = result.real(i, 9);
        r.physical = result.real(i, 10);
        r.display = result.text(i, 11);
        r.unitText = result.text(i, 12);
        r.alarm = result.text(i, 13);
        r.valid = result.integer(i, 14);
        r.quality = result.text(i, 15);
        r.batchId = result.text(i, 16);
        batch << r;
    }
    return batch;
}
QString SampleGrid::Column::description() const {
    return name + " · " + source + " · " + clockText(latest, true);
}
QList<SampleGrid::Column> History::sampleColumns(Range range) {
    auto db = database(range.device);
    auto result = db->query("SELECT point_id,arg_max(label,ms),arg_max(slave,ms),arg_max(fc,ms),"
                            "arg_max(address,ms),max(ms),arg_max(unit_text,ms) FROM samples WHERE " +
                            db->where(range) + " GROUP BY point_id ORDER BY max(ms) DESC,3,4,5,1");
    QList<SampleGrid::Column> columns;
    for (int i = 0; i < result.count(); ++i) {
        const QString source = QString("S%1 / FC%2 / %3")
                                   .arg(result.integer(i, 2))
                                   .arg(result.integer(i, 3))
                                   .arg(hex(result.integer(i, 4)));
        columns.append(
            {result.text(i, 0), result.text(i, 1), result.text(i, 6), source, result.integer(i, 5)});
    }
    return columns;
}
QList<QPair<QString, QString>> History::signalsFor(Range range) {
    QList<QPair<QString, QString>> fields;
    for (const auto &column : sampleColumns(range))
        fields << qMakePair(column.key, column.description());
    return fields;
}
SampleGrid History::preview(Range range, const QList<SampleGrid::Column> &columns) {
    SampleGrid grid;
    grid.columns = columns;
    if (columns.isEmpty())
        return grid;
    QHash<QString, int> indices;
    QStringList keys;
    for (int i = 0; i < columns.size(); ++i) {
        indices.insert(columns[i].key, i);
        keys << quoted(columns[i].key);
    }

    // Limit complete instants, not individual readings. A sparse row never fills in a stale value.
    auto db = database(range.device);
    const auto filter = db->where(range) + " AND point_id IN (" + keys.join(',') + ")";
    auto data = db->query("WITH recent AS (SELECT DISTINCT ms FROM samples WHERE " + filter +
                          " ORDER BY ms DESC LIMIT 1000) "
                          "SELECT ms,point_id,raw_text,display_value,words,alarm,physical,valid "
                          "FROM samples WHERE " +
                          filter + " AND ms >= (SELECT min(ms) FROM recent) ORDER BY ms DESC,rowid DESC");
    int first = 0;
    for (int i = 0; i < data.count(); ++i) {
        const auto time = data.integer(i, 0);
        const int column = indices.value(data.text(i, 1), -1);
        if (column < 0)
            continue;
        if (grid.rows.isEmpty() || grid.rows.constLast().time != time)
            first = grid.rows.size();
        // Multiple readings of the same point in one millisecond must not overwrite one another.
        int row = first;
        while (row < grid.rows.size() && grid.rows.at(row).cells.contains(column))
            ++row;
        if (row == grid.rows.size())
            grid.rows.append(SampleGrid::Row{time, {}});
        grid.rows[row].cells.insert(column, SampleGrid::Cell{data.text(i, 2), data.text(i, 3),
                                                             data.text(i, 4), data.text(i, 5),
                                                             data.real(i, 6), bool(data.integer(i, 7))});
    }
    return grid;
}
QHash<QString, Trace> History::traces(Range range, const QStringList &points, bool raw) {
    auto db = database(range.device);
    QHash<QString, Trace> lines;
    if (points.isEmpty())
        return lines;
    QStringList keys;
    for (const auto &point : points) {
        keys << quoted(point);
        lines[point].key = point;
    }
    const auto span = std::max<qint64>(1, (range.to - range.from + 899) / 900);
    // A single scan for all selected points. Retain actual rows at both ends,
    // extrema and a gap marker in each bucket, without four separate window sorts.
    auto sql = QString("WITH s AS MATERIALIZED (SELECT rowid AS seq,ms,point_id,label,unit_text,"
                       "%1 AS val, (ms - %2) // %3 AS bucket FROM samples WHERE ")
                   .arg(raw ? "raw_num" : "physical")
                   .arg(range.from)
                   .arg(span) +
               db->where(range) + " AND point_id IN (" + keys.join(',') +
               ")), chosen AS (SELECT unnest([arg_min(seq,ms),arg_max(seq,ms),"
               "arg_min(seq,val),arg_max(seq,val),min(seq) FILTER (WHERE val IS NULL)]) AS seq"
               " FROM s GROUP BY point_id,bucket)"
               " SELECT ms,val,label,unit_text,val IS NULL,point_id FROM s WHERE seq IN"
               " (SELECT seq FROM chosen) ORDER BY ms,seq";
    auto result = db->query(sql);
    for (int i = 0; i < result.count(); ++i) {
        auto &line = lines[result.text(i, 5)];
        if (line.points.isEmpty()) {
            line.title = result.text(i, 2);
            if (!raw)
                line.unit = result.text(i, 3);
        }
        line.points << QPointF(result.integer(i, 0), result.integer(i, 4) ? qQNaN() : result.real(i, 1));
    }
    return lines;
}
Trace History::trace(Range range, const QString &point, bool raw) {
    return traces(range, {point}, raw).value(point);
}
QJsonObject History::summary(int device) {
    if (device < 0)
        throw std::invalid_argument("设备编号无效");
    qint64 count = 0, devices = 0, first = 0, last = 0, alarms = 0, invalid = 0, experiments = 0,
           lockedCount = 0;
    eachStore(device, [&](Database &db, int, const QString &filter) {
        auto c = db.query("SELECT count(*),count(DISTINCT device),min(ms),max(ms),"
                          "count(*) FILTER (WHERE alarm<>''),count(*) FILTER (WHERE NOT valid) FROM samples" +
                          filter);
        if (c.integer(0, 0)) {
            first = count ? qMin(first, c.integer(0, 2)) : c.integer(0, 2);
            last = count ? qMax(last, c.integer(0, 3)) : c.integer(0, 3);
        }
        count += c.integer(0, 0);
        devices += c.integer(0, 1);
        alarms += c.integer(0, 4);
        invalid += c.integer(0, 5);
        auto e = db.query("SELECT count(*),count(*) FILTER (WHERE locked) FROM experiments" + filter);
        experiments += e.integer(0, 0);
        lockedCount += e.integer(0, 1);
    });
    return {{"deviceId", device},
            {"count", count},
            {"devices", devices},
            {"firstMs", count ? QJsonValue(first) : QJsonValue(QJsonValue::Null)},
            {"lastMs", count ? QJsonValue(last) : QJsonValue(QJsonValue::Null)},
            {"alarms", alarms},
            {"invalid", invalid},
            {"experiments", experiments},
            {"lockedExperiments", lockedCount}};
}
QJsonArray History::alarms(Range range, int limit, int offset) {
    auto db = database(range.device);
    if (limit < 1 || offset < 0)
        throw std::invalid_argument("分页参数无效");
    auto data = db->query("SELECT device,ms,point_id,label,slave,fc,address,raw_text,physical,unit_text,"
                          "alarm,batch_id,valid FROM samples WHERE " +
                          db->where(range) + " AND alarm<>'' ORDER BY ms DESC,rowid LIMIT " +
                          QString::number(limit) + " OFFSET " + QString::number(offset));
    QJsonArray rows;
    for (int i = 0; i < data.count(); ++i)
        rows.append(QJsonObject{
            {"deviceId", range.device},
            {"timestampMs", data.integer(i, 1)},
            {"point", data.text(i, 2)},
            {"name", data.text(i, 3)},
            {"slave", data.integer(i, 4)},
            {"fc", data.integer(i, 5)},
            {"address", data.integer(i, 6)},
            {"raw", data.text(i, 7)},
            {"physical", data.integer(i, 12) ? QJsonValue(data.real(i, 8)) : QJsonValue(QJsonValue::Null)},
            {"unit", data.text(i, 9)},
            {"alarm", data.text(i, 10)},
            {"batchId", data.text(i, 11)}});
    return rows;
}
QList<Experiment> History::experiments() {
    QList<Experiment> result;
    eachStore(0, [&](Database &db, int device, const QString &filter) {
        auto r = db.query("SELECT id,title,notes,device,begin_ms,end_ms,locked FROM experiments" + filter);
        for (int i = 0; i < r.count(); ++i)
            result << Experiment{r.text(i, 0),
                                 r.text(i, 1),
                                 r.text(i, 2),
                                 {device ? device : int(r.integer(i, 3)), r.integer(i, 4), r.integer(i, 5)},
                                 bool(r.integer(i, 6))};
    });
    std::stable_sort(result.begin(), result.end(),
                     [](const Experiment &a, const Experiment &b) { return a.range.from > b.range.from; });
    return result;
}
void History::save(Experiment e) {
    if (e.title.trimmed().isEmpty())
        throw std::invalid_argument("请填写实验名称");
    auto db = database(e.range.device);
    QString flag = e.locked ? "true" : "false";
    if (!e.id.isEmpty()) {
        auto r = db->query("UPDATE experiments SET title=" + quoted(e.title) + ",notes=" + quoted(e.notes) +
                           ",locked=" + flag + " WHERE id=" + quoted(e.id) +
                           " AND device=" + QString::number(db->key(e.range.device)));
        if (!r.changes())
            throw std::runtime_error("实验已删除");
        return;
    }
    if (!stats(e.range).count)
        throw std::invalid_argument("此时段没有采样记录");
    if (e.range.to > QDateTime::currentMSecsSinceEpoch() + 1)
        throw std::invalid_argument("请先结束实验");
    auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    db->query("INSERT INTO experiments VALUES(" + quoted(id) + "," +
              QString::number(db->key(e.range.device)) + "," + QString::number(e.range.from) + "," +
              QString::number(e.range.to) + "," + quoted(e.title) + "," + quoted(e.notes) + "," + flag + ")");
}
void History::forget(QString id, int device) {
    auto db = database(device);
    auto filter = device ? " AND device=" + QString::number(db->key(device)) : QString();
    if (!db->query("DELETE FROM experiments WHERE NOT locked AND id=" + quoted(id) + filter).changes())
        throw std::runtime_error("记录已删除或尚未解锁");
}
qint64 History::clean(Range range, Coverage before) {
    auto db = database(range.device);
    db->query("BEGIN");
    try {
        auto now = stats(range);
        if (before.count != now.count || before.protectedRows != now.protectedRows ||
            before.first != now.first || before.last != now.last)
            throw std::runtime_error("记录已变化，请重新预览。");
        auto count =
            db->query("DELETE FROM samples AS s WHERE " + db->where(range, "s.") + " AND NOT " + locked)
                .changes();
        if (count != now.count - now.protectedRows)
            throw std::runtime_error("清理数量不符");
        db->query("COMMIT");
        return count;
    } catch (...) {
        db->query("ROLLBACK");
        throw;
    }
}
// DuckDB stores UTC milliseconds. Resolve local offsets once per time-zone transition,
// keeping the batched COPY path and matching Qt's clock across DST boundaries.
static QString localMilliseconds(Range range) {
    const auto zone = QTimeZone::systemTimeZone();
    const auto from = QDateTime::fromMSecsSinceEpoch(range.from, QTimeZone::UTC);
    const auto to = QDateTime::fromMSecsSinceEpoch(range.to, QTimeZone::UTC);
    auto offset = zone.offsetFromUtc(from);
    QString clauses;
    for (const auto &change : zone.transitions(from, to)) {
        if (change.offsetFromUtc == offset)
            continue;
        clauses += QString(" WHEN ms<%1 THEN %2").arg(change.atUtc.toMSecsSinceEpoch()).arg(offset * 1000);
        offset = change.offsetFromUtc;
    }
    const auto last = QString::number(offset * 1000);
    return clauses.isEmpty() ? "ms+(" + last + ")" : "ms+(CASE" + clauses + " ELSE " + last + " END)";
}
void History::exportCsv(Range range, const QString &path) {
    auto db = database(range.device);
    // Write to a private temporary file and replace the destination only on success.
    QTemporaryDir dir;
    if (!dir.isValid())
        throw std::runtime_error("无法创建临时目录");
    auto file = dir.filePath("samples.csv");
    db->query(
        "COPY (SELECT strftime(epoch_ms(" + localMilliseconds(range) +
        "),'%Y-%m-%d %H:%M:%S.%g') AS local_time," +
        QString::number(range.device) +
        " AS device,slave,fc,address,printf('0x%04X',address) AS address_hex,label,words,raw_text,physical,"
        "unit_text,display_value,alarm,valid,quality,batch_id,ms AS timestamp_ms FROM samples WHERE " +
        db->where(range) + " ORDER BY ms,slave,fc,address) TO " + quoted(file) + " (FORMAT CSV,HEADER true)");
    QSaveFile target(path);
    QFile source(file);
    if (!source.open(QIODevice::ReadOnly) || !target.open(QIODevice::WriteOnly))
        throw std::runtime_error("无法打开导出文件");
    if (target.write("\xef\xbb\xbf", 3) != 3)
        throw std::runtime_error("无法写入文件");
    while (!source.atEnd()) {
        auto chunk = source.read(1024 * 1024);
        if (chunk.isEmpty() || target.write(chunk) != chunk.size())
            throw std::runtime_error("写入失败，请检查磁盘空间");
    }
    if (!target.commit())
        throw std::runtime_error("保存失败");
}
void History::checkpoint(int device) {
    eachStore(device, [](Database &db, int, const QString &) { db.query("CHECKPOINT"); });
}
void History::backup(const QString &path) {
    if (QFileInfo::exists(path))
        throw std::runtime_error("备份路径已存在");
    QTemporaryDir staging(QFileInfo(path).absolutePath() + "/.backup-XXXXXX");
    if (!staging.isValid())
        throw std::runtime_error(staging.errorString().toStdString());
    const auto temp = staging.filePath("snapshot.duckdb");
    {
        Database empty(temp);
    }
    eachStore(0, [&](Database &db, int device, const QString &filter) { db.copyRows(temp, filter, device); });
    if (!QFile::rename(temp, path))
        throw std::runtime_error("无法保存数据库备份");
}
qint64 History::expire(int device, qint64 before) {
    if (before <= 0)
        return 0;
    Range r{device, 0, before};
    return clean(r, stats(r));
}
} // namespace ps
