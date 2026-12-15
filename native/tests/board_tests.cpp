#include "board.h"
#include "config.h"
#include <QtTest>

using namespace ps;
namespace {
Device example(int id = 1) {
    auto device = Device::example();
    device.id = id;
    return device;
}
QVariantMap note(const QString &title) {
    return {{"kind", "note"}, {"title", title}, {"span", 2}, {"color", "orange"}};
}
} // namespace

class BoardTests : public QObject {
    Q_OBJECT
  private slots:
    void editAndRestore() {
        QTemporaryDir dir;
        const auto device = example();
        const auto point = device.groups.first().points.first().key;
        {
            Board model(dir.path());
            model.setDevice(device);
            QCOMPARE(model.points().size(), 4);
            const auto initial = model.tiles();
            QVERIFY(!initial.isEmpty());
            model.edit(false);
            model.remove(0);
            model.cancelEdit();
            QCOMPARE(model.tiles(), initial);
            model.edit(true);
            QVERIFY(model.tiles().isEmpty());
            QVERIFY(model.put(-1, note("一号工位")));
            QVariantMap gauge{{"kind", "gauge"}, {"key", point}, {"minimum", -10}, {"maximum", 100}};
            QVERIFY(model.put(-1, gauge));
            model.move(1, 0);
            model.resize(0, 3);
            QVERIFY(!model.save("  "));
            QVERIFY(!model.save(model.names().first()));
            QVERIFY(model.editing());
            QVERIFY(model.save("生产线"));
            QCOMPARE(model.current(), 1);
            QVERIFY(!model.editing());
            model.remove(1);
            QCOMPARE(model.tiles().size(), 2);
            QVERIFY(model.select(0));
            QCOMPARE(model.tiles(), initial);
            QVERIFY(model.select(1));
        }
        Board reopened(dir.path());
        reopened.setDevice(device);
        QCOMPARE(reopened.title(), "生产线");
        const auto tile = reopened.tiles().first().toMap();
        QCOMPARE(tile["span"].toInt(), 3);
        QCOMPARE(tile["minimum"].toDouble(), -10.);
        QCOMPARE(tile["key"].toString(), point);
        reopened.edit(false);
        reopened.reset();
        QVERIFY(reopened.tiles().size() > 2);
        reopened.cancelEdit();
        QCOMPARE(reopened.tiles().size(), 2);
        QVERIFY(reopened.erase());
        QCOMPARE(reopened.names().size(), 1);
        QVERIFY(!reopened.erase());
    }

    void isolationAndBackup() {
        QTemporaryDir dir;
        Config profiles;
        QString error;
        QVERIFY(profiles.open(dir.filePath("profiles.sqlite"), error));
        Device one = example(0), two = example(0);
        QVERIFY(profiles.save(one, error));
        QVERIFY(profiles.save(two, error));
        Board board(dir.path());
        board.setDevice(one);
        board.edit(false);
        QVERIFY(board.put(-1, note("设备 A")));
        QVERIFY(board.save("工位 A"));
        board.setDevice(two);
        QVERIFY(board.title() != "工位 A");
        board.edit(false);
        QVERIFY(!board.put(-1, {{"key", one.groups.first().points.first().key}, {"kind", "value"}}));
        QVERIFY(board.save("工位 B"));
        board.setDevice(one);
        QCOMPARE(board.title(), "工位 A");
        QTemporaryDir target;
        QVERIFY(profiles.backup(target.filePath("profiles.sqlite"), error));
        Board backup(target.path());
        backup.setDevice(two);
        QCOMPARE(backup.title(), "工位 B");
        backup.setDevice(one);
        QCOMPARE(backup.title(), "工位 A");
    }

    void dataAndStaleStates() {
        QTemporaryDir dir;
        Board model(dir.path());
        auto device = example();
        const auto group = device.groups.first();
        auto point = group.points[1];
        point.alarms << Rule{">", "转速过高", 200};
        model.setDevice(device);
        QHash<QString, Reading> latest;
        model.refresh(latest, false, {});
        auto reading = [&] { return model.values().value(point.key).toMap(); };
        QVERIFY(!reading()["valid"].toBool());
        latest[point.key] = decode(device, group, point, {800}, 1000);
        model.refresh(latest, true, {});
        QVERIFY(reading()["fresh"].toBool());
        QCOMPARE(reading()["display"].toString(), "800 rpm");
        QCOMPARE(reading()["alarm"].toString(), "转速过高");
        model.refresh(latest, true, {0});
        QCOMPARE(reading()["status"].toString(), "已暂停");
        QVERIFY(!reading()["fresh"].toBool());
        QVERIFY(reading()["alarm"].toString().isEmpty());
        model.refresh(latest, false, {});
        QCOMPARE(reading()["status"].toString(), "上次采样");
        QCOMPARE(reading()["trace"].toList().size(), 1);
        latest[point.key] = decode(device, group, point, {123}, 2000);
        model.refresh(latest, true, {});
        QCOMPARE(reading()["trace"].toList().size(), 2);
        latest[point.key].device = 42;
        model.refresh(latest, true, {});
        QVERIFY(!reading()["valid"].toBool());
        model.setDevice(example(2));
        QVERIFY(model.values().isEmpty());
    }

    void projectRoundTrip() {
        QTemporaryDir dir;
        const auto d = example();
        Board b(dir.path());
        b.setDevice(d);
        auto initial = b.projectData();
        b.edit(true);
        QVERIFY(b.put(-1, note("工位 A")));
        QCOMPARE(b.projectData(), initial);
        QVERIFY(b.save("自定义"));
        auto data = b.projectData();
        QString error;
        QVERIFY2(Board::validateProject(d, data, error), qPrintable(error));
        auto bad = data;
        bad["selected"] = 99;
        QVERIFY(!Board::validateProject(d, bad, error));
        QVERIFY(!b.setProjectData(bad));
        QCOMPARE(b.projectData(), data);
        QVERIFY(b.setProjectData({}));
        QCOMPARE(b.projectData(), initial);
        QVERIFY(b.setProjectData(data));
        QCOMPARE(b.projectData(), data);
        auto replacement = example();
        QVERIFY(Board::validateProject(replacement, data, error));
        b.setDevice(replacement);
        QCOMPARE(b.title(), "自定义");
        QVERIFY(b.select(0));
        QVERIFY(b.tiles().first().toMap()["key"].toString().isEmpty());
    }
    void importAndExport() {
        QTemporaryDir dir;
        Board model(dir.path());
        const auto d = example();
        const auto key = d.groups.first().points.first().key;
        model.setDevice(d);
        model.edit(true);
        QVERIFY(!model.put(-1, {{"kind", "control"}, {"key", key}}));
        QVERIFY(!model.put(-1, {{"kind", "qml"}, {"source", "arbitrary.qml"}}));
        QVERIFY(!model.put(-1, {{"kind", "gauge"}, {"key", key}, {"minimum", 10}, {"maximum", 0}}));
        QVERIFY(model.put(-1, note("<b>plain text</b>")));
        QVERIFY(model.save("模板"));
        const auto file = dir.filePath("layout.json");
        QVERIFY(model.saveFile(file));
        QVERIFY(model.select(0));
        QVERIFY(model.loadFile(file));
        QVERIFY(model.editing());
        QCOMPARE(model.tiles().first().toMap()["title"].toString(), "<b>plain text</b>");
        QCOMPARE(model.names().size(), 2);
        QVERIFY(model.save(model.title()));
        QCOMPARE(model.names().size(), 3);
        const auto names = model.names();
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"({"format":"probestation-board-1","tiles":[{"kind":"qml","source":"bad.qml"}]})");
        f.close();
        QVERIFY(!model.loadFile(file));
        QCOMPARE(model.names(), names);
        QVERIFY(!model.editing());
    }
};
QTEST_MAIN(BoardTests)
#include "board_tests.moc"
