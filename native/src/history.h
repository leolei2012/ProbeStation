#pragma once
#include "domain.h"
#include <memory>
#include <map>
#include <QColor>
namespace ps {
struct Range {
    int device = 0;
    qint64 from = 0, to = 0; // milliseconds UTC, exclusive end
};
struct Coverage {
    qint64 count = 0, first = 0, last = 0, protectedRows = 0;
};
struct Experiment {
    QString id, title, notes;
    Range range;
    bool locked = true;
};
struct Trace {
    QString key, title, unit;
    QVector<QPointF> points;
    QColor color;
};
struct SampleGrid {
    struct Column {
        QString key, name, unit, source;
        qint64 latest;
        QString description() const;
    };
    struct Cell {
        QString raw, display, words, alarm;
        double physical;
        bool valid;
    };
    struct Row {
        qint64 time;
        QHash<int, Cell> cells;
    };
    QList<Column> columns;
    QList<Row> rows;
};
struct Database;
class History {
    std::unique_ptr<Database> local;
    QString localPath;
    QMutex localMutex;
    // Only the UI thread changes bindings, after draining both storage queues.
    // A closed project keeps a null entry so old samples never leak from the local cache.
    std::map<int, std::unique_ptr<Database>> projects;
    Database *database(int device);
    QString localFilter() const;
    void eachStore(int device, const std::function<void(Database &, int, QString)> &visit);

  public:
    History();
    ~History();
    void open(const QString &path, bool lazy = false);
    QString pathFor(int device) const;
    void createProject(int source, const QString &folder, const QString &uuid);
    void openProject(int device, const QString &folder, const QString &uuid, bool migrate);
    void closeProject(int device);
    void append(const Batch &batch);
    Coverage stats(Range range);
    QList<SampleGrid::Column> sampleColumns(Range range);
    SampleGrid preview(Range range, const QList<SampleGrid::Column> &columns);
    Batch rows(Range range, int limit = 1000, int offset = 0, int fc = 0, int address = -1, int unit = 0,
               const QString &key = {});
    QJsonObject summary(int device = 0);
    QJsonArray alarms(Range range, int limit, int offset);
    void backup(const QString &path);
    qint64 expire(int device, qint64 before);
    QList<QPair<QString, QString>> signalsFor(Range range);
    QHash<QString, Trace> traces(Range range, const QStringList &points, bool raw = false);
    Trace trace(Range range, const QString &point, bool raw = false);
    QList<Experiment> experiments();
    void save(Experiment item);
    void forget(QString id, int device = 0);
    qint64 clean(Range range, Coverage preview);
    void exportCsv(Range range, const QString &path);
    void checkpoint(int device = 0);
};
} // namespace ps
