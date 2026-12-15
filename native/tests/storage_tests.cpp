#include "history.h"
#include <QtConcurrent>
#include <QtTest>

using namespace ps;
class StorageTests : public QObject {
    Q_OBJECT
  private slots:
    void projectHistory() {
        QTemporaryDir dir;
        const auto local = dir.filePath("history.duckdb");
        const auto first = dir.filePath("工程 A");
        const auto second = dir.filePath("工程 B");
        const auto copy = dir.filePath("副本");
        const auto backup = dir.filePath("backup.duckdb");
        for (const auto &folder : {first, second, copy})
            QVERIFY(QDir().mkdir(folder));
        const auto a = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto b = QUuid::createUuid().toString(QUuid::WithoutBraces);
        auto sample = [](int id, int time) {
            Reading r;
            r.device = id;
            r.time = time;
            r.key = "rpm";
            r.name = "转速";
            r.raw = QString::number(time);
            r.number = r.physical = time;
            r.valid = true;
            r.alarm = "高转速";
            return r;
        };
        {
            History h;
            h.open(local);
            h.append({sample(9, 100), sample(12, 200)});
            h.save({"", "保留记录", "备注", {9, 100, 101}, true});
            h.closeProject(9);
            h.openProject(9, first, a, true);
            h.openProject(12, second, b, true);
            QCOMPARE(h.summary()["count"].toInt(), 2);
            QCOMPARE(h.experiments().size(), 1);
            QCOMPARE(h.stats({9, 0, 500}).protectedRows, 1);
            QCOMPARE(h.stats({12, 0, 500}).first, 200);
            h.append({sample(9, 300)});
            QCOMPARE(h.summary()["count"].toInt(), 3);
            QCOMPARE(h.summary()["devices"].toInt(), 2);
            h.backup(backup);
            h.createProject(9, copy, QUuid::createUuid().toString(QUuid::WithoutBraces));
            h.closeProject(9);
            QCOMPARE(h.experiments().size(), 0);
            QCOMPARE(h.summary()["count"].toInt(), 1);
            QVERIFY_EXCEPTION_THROWN(h.rows({9, 0, 500}), std::runtime_error);
            QVERIFY_EXCEPTION_THROWN(h.openProject(9, first, b, false), std::runtime_error);
            h.openProject(9, first, a, true);
            QCOMPARE(h.stats({9, 0, 500}).count, 2);
        }
        {
            History original, restored;
            original.open(local);
            QCOMPARE(original.stats({9, 0, 500}).count, 1);
            restored.open(backup);
            QCOMPARE(restored.stats({9, 0, 500}).count, 2);
            QCOMPARE(restored.stats({12, 0, 500}).count, 1);
            QCOMPARE(restored.experiments().first().range.device, 9);
        }
        // A different computer may already have assigned the original device number.
        QTemporaryDir fresh;
        const auto other = fresh.filePath("新位置");
        QVERIFY(QDir().mkpath(other + "/data"));
        QVERIFY(QFile::copy(first + "/data/history.duckdb", other + "/data/history.duckdb"));
        History moved;
        moved.open(fresh.filePath("history.duckdb"), true);
        moved.openProject(31, other, a, false);
        Range range{31, 0, 500};
        QCOMPARE(moved.rows(range).first().device, 31);
        QCOMPARE(moved.rows(range).first().time, 300);
        QCOMPARE(moved.alarms(range, 1, 0).first()["deviceId"].toInt(), 31);
        QCOMPARE(moved.trace(range, "rpm").points.size(), 2);
        QCOMPARE(moved.signalsFor(range).size(), 1);
        auto e = moved.experiments().first();
        QCOMPARE(e.range.device, 31);
        QCOMPARE(e.notes, "备注");
        QVERIFY(e.locked);
        QCOMPARE(moved.clean(range, moved.stats(range)), 1);
        e.locked = false;
        moved.save(e);
        moved.forget(e.id, 31);
        QVERIFY(moved.experiments().isEmpty());
        QCOMPARE(moved.expire(31, 500), 1);
        QVERIFY(!QFileInfo::exists(fresh.filePath("history.duckdb")));
    }
    void multiTrace() {
        QTemporaryDir dir;
        History h;
        h.open(dir.filePath("curves.duckdb"));
        QVERIFY(h.summary()["firstMs"].isNull());
        Range range{1, 10000, 19000};
        Batch data;
        for (int i = 0; i < 9000; ++i) {
            Reading sample;
            sample.key = "a'point";
            sample.device = 1;
            sample.name = "温度";
            sample.unitText = "°C";
            sample.time = 10000 + i;
            sample.valid = (i != 6);
            sample.number = (i == 3 ? 150 : i == 7 ? -100 : 5);
            sample.physical = sample.number * 0.1;
            if (i == 3 || i == 7)
                sample.alarm = "超限";
            data << sample;
            sample.key = "other";
            sample.name = "频率";
            sample.unitText = "Hz";
            sample.valid = true;
            sample.alarm.clear();
            sample.number = sample.physical = i;
            data << sample;
        }
        h.append(data);
        auto lines = h.traces(range, {"a'point", "other", "empty"});
        QCOMPARE(lines.size(), 3);
        QVERIFY(lines["empty"].points.isEmpty());
        auto &curve = lines["a'point"];
        QCOMPARE(curve.unit, "°C");
        QCOMPARE(curve.title, "温度");
        QCOMPARE(curve.points.at(0), QPointF(10000, 0.5));
        QCOMPARE(curve.points.at(1), QPointF(10003, 15));
        QVERIFY(qIsNaN(curve.points.at(2).y()));
        QCOMPARE(curve.points.at(3), QPointF(10007, -10));
        QCOMPARE(curve.points.at(4), QPointF(10009, 0.5));
        QCOMPARE(curve.points.last(), QPointF(18999, 0.5));
        QCOMPARE(h.trace(range, "a'point", true).points.at(1).y(), 150.);
        QCOMPARE(lines["other"].points.size(), 1800);
        auto summary = h.summary();
        QCOMPARE(summary["count"].toInt(), 18000);
        QCOMPARE(summary["devices"].toInt(), 1);
        QCOMPARE(summary["invalid"].toInt(), 1);
        QCOMPARE(summary["alarms"].toInt(), 2);
        QCOMPARE(h.summary(2)["count"].toInt(), 0);
        auto alarms = h.alarms(range, 1, 1);
        QCOMPARE(alarms.count(), 1);
        QCOMPARE(alarms.first()["timestampMs"].toInteger(), 10003);
        QCOMPARE(alarms.first()["alarm"].toString(), "超限");
    }

    void writeDuringExport() {
        QTemporaryDir dir;
        History h;
        h.open(dir.filePath("concurrent.duckdb"));
        Range range{1, 1, 1000000};
        Reading sample;
        sample.key = "1";
        sample.name = "转速";
        sample.device = 1;
        sample.valid = true;
        Batch batch;
        for (int i = 1; i <= 20000; ++i) {
            sample.time = i;
            batch << sample;
        }
        h.append(batch);
        QSemaphore started;
        auto writer = QtConcurrent::run([&] {
            started.release();
            for (int b = 0; b < 10; ++b) {
                Batch extra = batch.mid(0, 500);
                for (auto &r : extra)
                    r.time += 20000 + 500 * b;
                h.append(extra);
            }
        });
        started.acquire();
        auto path = dir.filePath("snapshot.csv");
        h.exportCsv(range, path);
        writer.waitForFinished();
        QFile csv(path);
        QVERIFY(csv.open(QIODevice::ReadOnly));
        auto count = csv.readAll().count('\n') - 1;
        QVERIFY(count >= 20000 && count <= 25000);
        QCOMPARE(count % 500, 0);
        QCOMPARE(h.stats(range).count, 25000);
        QCOMPARE(h.rows(range, 1).first().time, 25000);
    }
};
QTEST_MAIN(StorageTests)
#include "storage_tests.moc"
