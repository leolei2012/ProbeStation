#include "board.h"
#include "live.h"
#include "plot.h"
#include "gateway.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include "archive.h"
#include "panels.h"
#include "projects.h"
#include "projectfixture.h"
#include "window.h"
#include <QtTest>
#include <QFileDialog>
#include <QMessageBox>
#include <QLineEdit>
#include <QToolButton>

using namespace ps;

namespace {
QJsonObject readProject(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QString pointsPath(const QString &path) {
    return QFileInfo(path).dir().filePath("points.json");
}

QString layoutPath(const QString &path) {
    return QFileInfo(path).dir().filePath("layout.json");
}

bool writeProject(const QString &path, const QJsonObject &project) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    const auto bytes = QJsonDocument(project).toJson();
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
} // namespace

class ProjectsTests : public QObject {
    Q_OBJECT
  private slots:
    void pointFileAndMigration() {
        QTemporaryDir dir;
        const auto file = dir.filePath("工程/工程.psproj");
        QString error;
        ProjectFiles state;
        state.device = Device::example();
        state.device.groups[0].frameLimit = 2;
        state.device.groups[0].chunkGap = 15;
        QVERIFY2(state.create(file, error), qPrintable(error));
        const auto entry = readProject(file);
        const auto table = readProject(pointsPath(file));
        QCOMPARE(entry["version"].toInt(), 3);
        QCOMPARE(entry["points"].toString(), "points.json");
        QVERIFY(!entry["device"].toObject().contains("groups"));
        QCOMPARE(table["projectId"], entry["projectId"]);
        QCOMPARE(table["groups"][0]["frameLimit"].toInt(), 2);
        QCOMPARE(table["groups"][0]["chunkGap"].toInt(), 15);
        QCOMPARE(table["groups"], state.device.json()["groups"]);
        QCOMPARE(readState(file).device.json(), state.device.json());

        auto legacy = entry;
        legacy["version"] = 2;
        legacy["device"] = state.device.json();
        legacy.remove("points");
        QVERIFY(writeProject(file, legacy));
        QVERIFY(QFile::remove(pointsPath(file)));
        QVERIFY2(state.read(file, error), qPrintable(error));
        state.page = 2;
        QVERIFY2(state.save(file, true, error), qPrintable(error));
        QCOMPARE(readProject(file), legacy);
        QVERIFY(!QFileInfo::exists(pointsPath(file)));
        // A hand-written file next to an older project is not ours to overwrite.
        const QJsonObject unrelated{{"manual", true}};
        QVERIFY(writeProject(pointsPath(file), unrelated));
        QVERIFY(!state.save(file, false, error));
        QCOMPARE(readProject(pointsPath(file)), unrelated);
        QCOMPARE(readProject(file), legacy);
        QVERIFY(QFile::remove(pointsPath(file)));
        error.clear();
        QVERIFY2(state.save(file, false, error), qPrintable(error));
        QCOMPARE(readProject(file), entry);
        QCOMPARE(readProject(pointsPath(file)), table);

        auto &point = state.device.groups[0].points[0];
        point.name = "频率修订";
        point.labels = {{"1", "运行"}};
        point.alarms = {Rule{">=", "超限", 20}};
        QVERIFY2(state.saveDevice(file, error), qPrintable(error));
        QCOMPARE(readProject(file), entry);
        QCOMPARE(readState(file).device.json(), state.device.json());
        auto other = table;
        other["projectId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVERIFY(writeProject(pointsPath(file), other));
        QVERIFY(!state.saveDevice(file, error));
        QVERIFY(error.contains("points.json"));
        QVERIFY(!state.save(file, false, error));
        QCOMPARE(readProject(pointsPath(file)), other);
        ProjectFiles check;
        QVERIFY(!check.read(file, error));
        QVERIFY(error.contains("points.json"));
        QVERIFY(QFile::remove(pointsPath(file)));
        QVERIFY(!check.read(file, error));
        QVERIFY(error.contains("points.json"));
    }

    void portablePointSelections() {
        QTemporaryDir dir, fresh;
        const auto path = dir.filePath("波形/波形.psproj");
        QString error, liveKey;
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            w.show();
            auto projects = w.findChild<Projects *>();
            auto live = w.findChild<Live *>();
            auto archive = w.findChild<Archive *>();
            w.action("demo");
            const int id = w.deviceId();
            QTest::qWait(80);
            w.action("toggle");
            QVERIFY2(projects->saveFile(path), qPrintable(projects->error()));
            const auto points = readProject(pointsPath(path)).value("groups")[0]["points"].toArray();
            liveKey = points[1]["key"].toString();
            live->clearCurves();
            live->toggleCurve(liveKey);
            live->setWindowSeconds(95);
            live->setUseRaw(true);
            live->setPlotVisible(false);
            live->setOnlyAlarms(true);
            live->setOnlySelected(true);
            live->foldAll(true);
            w.go(2);
            archive->recent(15);
            QTRY_COMPARE(archive->fields().size(), 4);
            archive->setSelectedFields({2, 0});
            archive->setRaw(true);
            QTRY_COMPARE(archive->historyCurveCount(), 2);
            QTRY_VERIFY(!archive->historyPlot()->plotArea().isEmpty());
            QVERIFY(archive->historyPlot()->setTickSpacing(1000, 50));
            archive->saveColumnWidth(0, 231);
            archive->setPlotVisible(false);
            w.setSidebar(false);
            w.findChild<QToolButton *>("showPollStats")->setChecked(true);
            auto view = [&] { return readProject(layoutPath(path))["views"].toObject(); };
            QTRY_COMPARE(view().value("history")["points"].toArray().size(), 2);
            QCOMPARE(view().value("history")["points"][0].toString(), points[2]["key"].toString());
            QCOMPARE(view().value("live")["points"][0].toString(), liveKey);
            QCOMPARE(view().value("live")["windowSeconds"].toInt(), 95);
            QVERIFY(view().value("live")["onlySelected"].toBool());
            QTRY_VERIFY(view().value("workspace")["pollStats"].toBool());
            QVERIFY(!projects->modified());
            w.action("demo");
            w.action("toggle");
            QCOMPARE(live->windowSeconds(), 600);
            QVERIFY(!live->onlyAlarms());
            QVERIFY(!live->onlySelected());
            QVERIFY(live->plotVisible());
            QVERIFY(!live->useRaw());
            QVERIFY(archive->selectedFields().isEmpty());
            QVERIFY(w.choose(id));
            QCOMPARE(live->windowSeconds(), 95);
            QVERIFY(live->onlySelected());
            QTRY_COMPARE(archive->historyCurveCount(), 2);
            QCOMPARE(archive->selectedFields(), (QVariantList{2, 0}));
            QVERIFY(!w.hasSidebar());
            QVERIFY(w.close());
        }
        // A clean local cache must obtain the choices from the portable project.
        {
            Window w(fresh.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            w.show();
            QVERIFY(w.openProject(path));
            auto live = w.findChild<Live *>();
            auto archive = w.findChild<Archive *>();
            QTRY_COMPARE(archive->historyCurveCount(), 2);
            QCOMPARE(archive->selectedFields(), (QVariantList{2, 0}));
            QCOMPARE(archive->columnWidth(0), 231);
            QCOMPARE(archive->preset(), 15);
            QVERIFY(archive->raw() && !archive->plotVisible());
            archive->setPlotVisible(true);
            QTRY_COMPARE(archive->historyPlot()->tickSpacing(), QSizeF(1000, 50));
            QCOMPARE(live->windowSeconds(), 95);
            QVERIFY(live->useRaw() && !live->plotVisible() && live->onlyAlarms());
            QVERIFY(live->onlySelected());
            QCOMPARE(live->traceCount(), 1);
            live->toggleCurve(liveKey);
            QCOMPARE(live->traceCount(), 0);
            QVERIFY(!w.hasSidebar());
            QVERIFY(w.findChild<QToolButton *>("showPollStats")->isChecked());
            archive->setSelectedFields({});
            QVERIFY(w.close());
        }
        {
            Window w(fresh.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            auto archive = w.findChild<Archive *>();
            QTRY_COMPARE(archive->fields().size(), 4);
            QVERIFY(archive->selectedFields().isEmpty());
            QCOMPARE(w.findChild<Live *>()->traceCount(), 0);
            QVERIFY(w.close());
        }
    }

    void bundledProjects() {
        auto examples = QFileInfo(QString::fromUtf8(__FILE__)).dir();
        QVERIFY(examples.cd("../examples"));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto panels = w.findChild<Panels *>();
        auto board = w.findChild<Board *>();
        QVERIFY(panels && board);
        w.show();
        const QStringList files{"DriveDemo.psproj", "OverviewDemo.psproj"};
        const QStringList titles{"驱动仪表", "点位总览"};
        QList<int> ids;
        QSet<QString> keys, names;
        for (int i = 0; i < files.size(); ++i) {
            const auto name = QFileInfo(files.at(i)).completeBaseName();
            const auto path = dir.filePath(name + "/" + files.at(i));
            QVERIFY(QDir().mkdir(dir.filePath(name)));
            QVERIFY(QFile::copy(examples.filePath(name + "/" + files.at(i)), path));
            QVERIFY(QFile::copy(examples.filePath(name + "/layout.json"), layoutPath(path)));
            QVERIFY(copyProjectAssets(QDir(examples.filePath(name)), QFileInfo(path).dir()));
            const auto device = readProject(path)["device"].toObject();
            QCOMPARE(device["transport"].toString(), QString("demo"));
            QVERIFY2(w.openProject(path), qPrintable(path));
            QVERIFY(w.deviceId() > 0 && !w.running());
            ids << w.deviceId();
            names << w.deviceName();
            QCOMPARE(w.deviceList().size(), i + 1);
            const auto points = readProject(pointsPath(path)).value("groups")[0]["points"].toArray();
            QCOMPARE(points.size(), 4);
            QCOMPARE(board->points().size(), points.size());
            for (int j = 0; j < points.size(); ++j) {
                QCOMPARE(points.at(j)["address"].toInt(), 0x3000 + j);
                const auto key = points.at(j)["key"].toString();
                QVERIFY(!key.isEmpty() && !keys.contains(key));
                keys << key;
                QCOMPARE(board->points().at(j).toMap().value("key").toString(), key);
            }
            QCOMPARE(w.pageIndex(), 1);
            QCOMPARE(panels->current(), i + 1);
            QCOMPARE(panels->names().value(panels->current()), titles.at(i));
            QTRY_VERIFY2(panels->loaded(), qPrintable(panels->error()));
        }
        QCOMPARE(names.size(), 2);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(200);
            QVERIFY(w.grab().save("projects.png"));
        }
        QVERIFY(w.choose(ids.first()));
        QCOMPARE(panels->current(), 1);
        QTRY_VERIFY2(panels->loaded(), qPrintable(panels->error()));
        const auto projectStates = w.projectStates();
        for (const auto &state : projectStates)
            QVERIFY(!state.toMap().value("running").toBool());
        QVERIFY(w.findChildren<Channel *>().isEmpty());

        // A project without QML must stay independent of a running project with a dashboard.
        auto projects = w.findChild<Projects *>();
        QVERIFY(projects);
        QVERIFY(w.navigate(ids.last(), 0));
        projects->closeCurrent();
        QVERIFY(w.navigate(ids.first(), 1));
        w.action("toggle");
        w.action("demo");
        const int plain = w.deviceId();
        QCOMPARE(w.pageIndex(), 0);
        QVERIFY(!panels->available());
        QVERIFY(!w.navigate(plain, 1));
        QVERIFY(w.navigate(ids.first(), 1));
        QTRY_VERIFY(panels->loaded());
        QVERIFY(w.running());
        const auto rows = w.deviceList();
        QCOMPARE(rows.size(), 2);
        QVERIFY(rows.first().toMap().value("hasBoard").toBool());
        QVERIFY(!rows.last().toMap().value("hasBoard").toBool());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(1650);
            QVERIFY(w.grab().save("project-tree.png"));
        }
        QVERIFY(w.choose(plain));
        QVERIFY(w.running());
        QCOMPARE(w.pageIndex(), 0);
        w.action("toggle");
        QVERIFY(w.choose(ids.first()));
        w.action("toggle");
    }

    void reloadBundledCopy() {
        QTemporaryDir dir;
        const auto source = QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../examples/DriveDemo");
        const QDir folder(dir.filePath("DriveDemo"));
        QVERIFY(QDir().mkpath(folder.path()));
        for (const auto &file : {"DriveDemo.psproj", "layout.json"})
            QVERIFY(QFile::copy(QDir(source).filePath(file), folder.filePath(file)));
        QVERIFY(copyProjectAssets(QDir(source), folder));
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        const auto entry = folder.filePath("DriveDemo.psproj");
        QVERIFY(w.openProject(entry));
        auto projects = w.findChild<Projects *>();
        auto panels = w.findChild<Panels *>();
        QVERIFY(panels->loaded());
        const auto old = panels->projectData();
        QFile code(folder.filePath("HMI/qml/驱动仪表.qml"));
        QVERIFY(code.open(QIODevice::WriteOnly));
        QVERIFY(code.write("import QtQuick\nItem { objectName: 'editedTemplate' }") > 0);
        code.close();
        int count = 0;
        QTimer replies;
        connect(&replies, &QTimer::timeout, &w, [&] {
            if (auto prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                ++count;
                prompt->button(count == 1 ? QMessageBox::Cancel : QMessageBox::Yes)->click();
            }
        });
        replies.start(20);
        projects->reloadPanel();
        QCOMPARE(count, 1);
        QCOMPARE(panels->projectData(), old);
        projects->reloadPanel();
        replies.stop();
        QCOMPARE(count, 2);
        QVERIFY(panels->loaded());
        QVERIFY(panels->projectData()["templates"].toObject().value("1")["source"].toString().contains(
            "editedTemplate"));
        QVERIFY2(projects->saveFile(entry), qPrintable(projects->error()));
        QCOMPARE(readState(entry).qml, panels->projectData());
        QVERIFY(w.close());
    }

    void optionalDashboard() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        w.action("demo");
        const int id = w.deviceId();
        auto panels = w.findChild<Panels *>();
        auto projects = w.findChild<Projects *>();
        QVERIFY(panels && projects);
        auto hasBoard = [&] { return w.deviceList().first().toMap().value("hasBoard").toBool(); };
        QVERIFY(!hasBoard());
        QVERIFY(!w.navigate(id, 1));
        QCOMPARE(w.pageIndex(), 0);
        const QString file = dir.filePath("Test.qml");
        QFile source(file);
        QVERIFY(source.open(QIODevice::WriteOnly));
        source.write("import QtQuick\nRectangle { objectName: 'portable'; color: '#304050' }");
        source.close();

        // Drive the actual first-import action when the page and its host do not exist yet.
        const auto attr = Qt::AA_DontUseNativeDialogs;
        const bool old = QApplication::testAttribute(attr);
        QApplication::setAttribute(attr);
        auto restore = qScopeGuard([&] { QApplication::setAttribute(attr, old); });
        QMessageBox::StandardButton reply = QMessageBox::Cancel;
        QTimer input;
        QStringList prompts;
        connect(&input, &QTimer::timeout, &input, [&] {
            if (auto picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
                auto entry = picker->findChild<QLineEdit *>("fileNameEdit");
                if (!entry) {
                    picker->reject();
                    return;
                }
                entry->setText(QDir::toNativeSeparators(file));
                QMetaObject::invokeMethod(picker, "accept", Qt::QueuedConnection);
            } else if (auto question = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                prompts << question->windowTitle() + " " + question->text();
                if (auto button = question->button(reply))
                    button->click();
                else
                    question->reject();
            }
        });
        input.start(30);
        w.action("importQml");
        QVERIFY2(prompts.size() == 1 && prompts.first().contains("是否信任"), qPrintable(prompts.join("\n")));
        QCOMPARE(w.pageIndex(), 0);
        QVERIFY(!hasBoard());
        reply = QMessageBox::Yes;
        w.action("importQml");
        QVERIFY2(prompts.size() == 2 && prompts.last().contains("是否信任"), qPrintable(prompts.join("\n")));
        QVERIFY2(panels->loaded(), qPrintable(panels->error()));
        QVERIFY(hasBoard());
        QCOMPARE(w.pageIndex(), 1);
        const auto saved = dir.filePath("Portable/Portable.psproj");
        QVERIFY(projects->saveFile(saved));
        const auto manifest = readProject(layoutPath(saved));
        QCOMPARE(manifest["version"].toInt(), 2);
        QCOMPARE(manifest["qml"]["interfaces"][0].toString(), "HMI/Test.json");
        const auto portable = readProject(dir.filePath("Portable/HMI/Test.json"));
        QCOMPARE(portable["qml"].toString(), "qml/Test.qml");
        QVERIFY(!portable.contains("source") && !portable.contains("path"));
        const auto localQml = dir.filePath("Portable/HMI/qml/Test.qml");
        QVERIFY(QFileInfo::exists(localQml));
        QVERIFY(readState(saved).qml["interfaces"][0]["source"].toString().contains("portable"));
        QFile edit(localQml);
        QVERIFY(edit.open(QIODevice::WriteOnly));
        QVERIFY(edit.write("import QtQuick\nItem { objectName: 'editedInProject' }") > 0);
        edit.close();
        QVERIFY(!projects->saveFile(saved));
        projects->reloadPanel();
        QVERIFY2(panels->projectData()["interfaces"][0]["source"].toString().contains("editedInProject"),
                 qPrintable(projects->error()));
        QVERIFY2(projects->saveFile(saved), qPrintable(projects->error()));
        QCOMPARE(readProject(layoutPath(saved))["startupPage"].toString(), "dashboard");
        panels->remove();
        QTRY_COMPARE(readProject(layoutPath(saved))["startupPage"].toString(), "live");
        QVERIFY(!projects->modified());
        QVERIFY(!hasBoard());
        QCOMPARE(w.pageIndex(), 0);
        QVERIFY(!w.navigate(id, 1));
        QVERIFY(QFileInfo::exists(file));
        QVERIFY(!QFileInfo::exists(localQml));
        QVERIFY(!QFileInfo::exists(dir.filePath("Portable/HMI/Test.json")));
        w.action("toggle");
    }

    void saveAndReopen() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("压缩机 A/压缩机 A.psproj");
        QString error;
        int id;
        QVariantList points;
        QJsonObject dashboard, qml;
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            auto projects = w.findChild<Projects *>();
            auto board = w.findChild<Board *>();
            auto panels = w.findChild<Panels *>();
            QVERIFY(projects && board && panels);
            w.action("demo");
            id = w.deviceId();
            QVERIFY(id > 0 && w.running());
            w.action("toggle");
            QVERIFY(!w.running());
            points = board->points();
            QCOMPARE(points.size(), 4);
            QVERIFY2(projects->saveFile(path), qPrintable(projects->error()));
            QCOMPARE(projects->path(), QFileInfo(path).canonicalFilePath());
            const auto uuid = readProject(path)["projectId"].toString();
            QVERIFY(!QUuid(uuid).isNull());
            QVERIFY(!projects->modified());

            board->edit();
            QVERIFY(board->editing());
            QVERIFY(!projects->saveFile(path));
            board->move(0, 1);
            QVERIFY2(board->save("频率与转速"), qPrintable(board->error()));
            dashboard = board->projectData();
            QTRY_COMPARE(readState(path).dashboard, dashboard);
            QVERIFY(!projects->modified());
            panels->setProjectData(
                {{"selected", 0},
                 {"interfaces",
                  QJsonArray{QJsonObject{{"name", "现场面板"}, {"source", "import QtQuick\nItem {}"}}}}});
            qml = panels->projectData();
            QVERIFY2(projects->saveFile(path), qPrintable(projects->error()));
            QVERIFY(!projects->modified());
            const auto saved = readProject(path);
            QCOMPARE(saved["projectId"].toString(), uuid);
            QVERIFY(!saved.contains("dashboard") && !saved.contains("qml"));
            QCOMPARE(saved["layout"].toString(), "layout.json");
            const auto view = readProject(layoutPath(path));
            QCOMPARE(view["dashboard"]["pages"][0].toString(), "HMI/频率与转速.json");
            QCOMPARE(view["qml"]["interfaces"][0].toString(), "HMI/现场面板.json");
            QCOMPARE(readState(path).dashboard, dashboard);
            QCOMPARE(readState(path).qml, qml);
            QCOMPARE(projects->recent().size(), 1);
            QVERIFY(projects->openFile(path));
            QCOMPARE(w.deviceId(), id);
            QCOMPARE(w.deviceList().size(), 1);

            // Do not overwrite external changes or silently reload an open project.
            auto external = saved;
            auto profile = external["device"].toObject();
            profile["name"] = "外部修改的设备";
            external["device"] = profile;
            QVERIFY(writeProject(path, external));
            QVERIFY(!projects->openFile(path));
            QVERIFY(!projects->error().isEmpty());
            QVERIFY(!projects->saveFile(path));
            QVERIFY(!projects->error().isEmpty());
            QCOMPARE(readProject(path), external);
            QVERIFY(w.deviceName() != profile["name"].toString());
            QVERIFY(!projects->modified());
            projects->closeCurrent();
            QVERIFY(w.deviceList().isEmpty());
            QVERIFY(!projects->isOpen(id));
        }

        // A local project ID must survive closing the app, even if the file was edited.
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        QVERIFY(w.deviceList().isEmpty());
        QVERIFY(w.openProject(path));
        QCOMPARE(w.deviceId(), id);
        QCOMPARE(w.deviceName(), QString("外部修改的设备"));
        QVERIFY(!w.running());
        auto board = w.findChild<Board *>();
        auto panels = w.findChild<Panels *>();
        QVERIFY(board && panels);
        QCOMPARE(board->points(), points);
        QCOMPARE(board->projectData(), dashboard);
        QCOMPARE(panels->projectData(), qml);
    }

    void upgradeSharedHistory() {
        QTemporaryDir dir;
        auto entry = dir.filePath("设备/设备.psproj");
        auto local = dir.filePath("history.duckdb");
        QString error;
        ProjectFiles existing;
        existing.device = Device::example();
        {
            Config cache;
            QVERIFY(cache.open(dir.filePath("profiles.sqlite"), error));
            QVERIFY(cache.save(existing.device, error));
            QVERIFY(existing.create(entry, error)); // Previously registered, without a project database.
            const auto id = existing.device.id;
            const auto key = "device/" + QString::number(id) + "/";
            QSettings registry(dir.filePath("projects.ini"), QSettings::IniFormat);
            registry.setValue(key + "file", entry);
            registry.setValue(key + "uuid", existing.uuid);
            registry.setValue("ids/" + existing.uuid, id);
            History old;
            old.open(local);
            const auto group = existing.device.groups.first();
            const auto now = QDateTime::currentMSecsSinceEpoch() - 500;
            old.append({decode(existing.device, group, group.points.first(), {51}, now)});
            old.save({"", "原实验", "采集备注", {id, now, now + 1}, true});
        }
        for (int i = 0; i < 2; ++i) {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            QCOMPARE(w.deviceId(), existing.device.id);
            QVERIFY(QFileInfo::exists(dir.filePath("设备/data/history.duckdb")));
            auto archive = w.findChild<Archive *>();
            archive->recent(60);
            QTRY_VERIFY(!archive->fields().isEmpty());
            archive->setSelectedFields({0});
            QTRY_COMPARE(archive->rows()->rowCount(), 1);
            archive->loadExperiments();
            QTRY_COMPARE(archive->records().size(), 1);
            if (i == 1) {
                w.action("backup");
                QDir backups(dir.filePath("backups"));
                auto names = [&] {
                    return backups.entryList({"*-*-???"}, QDir::Dirs | QDir::NoDotAndDotDot);
                };
                QTRY_COMPARE(names().size(), 1);
                auto folder = backups.filePath(names().first());
                Window restored(folder);
                QVERIFY2(restored.initialize(error), qPrintable(error));
                QCOMPARE(restored.deviceId(), w.deviceId());
                auto records = restored.findChild<Archive *>();
                records->loadExperiments();
                QTRY_COMPARE(records->records().size(), 1);
                records->recent(60);
                QTRY_VERIFY(!records->fields().isEmpty());
                QVERIFY(records->selectedFields().isEmpty());
                records->setSelectedFields({0});
                QTRY_COMPARE(records->rows()->rowCount(), 1);
                QVERIFY(restored.close());
            }
            QVERIFY(w.close());
        }
        History old;
        old.open(local);
        QCOMPARE(old.summary()["count"].toInt(), 1);
        QCOMPARE(old.experiments().size(), 1);
    }
    void portableHistory() {
        QTemporaryDir dir, other;
        const auto entry = dir.filePath("温度/温度.psproj");
        const auto copy = dir.filePath("副本/副本.psproj");
        const auto dbPath = dir.filePath("温度/data/history.duckdb");
        QString error;
        int device;
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            auto projects = w.findChild<Projects *>();
            auto archive = w.findChild<Archive *>();
            ProjectFiles project;
            project.device = Device::example();
            project.device.transport = "demo";
            QVERIFY2(project.create(entry, error), qPrintable(error));
            QVERIFY2(projects->openFile(entry), qPrintable(projects->error()));
            device = w.deviceId();
            QVERIFY(QFileInfo::exists(dbPath));
            QVERIFY(!QFileInfo::exists(dir.filePath("history.duckdb")));
            w.action("toggle");
            QTest::qWait(80);
            w.action("toggle");
            archive->recent(60);
            QTRY_VERIFY(!archive->fields().isEmpty());
            archive->setSelectedFields({0});
            QTRY_VERIFY(archive->hasData());
            archive->saveExperiment({}, "工程实验", "留档", true);
            archive->loadExperiments();
            QTRY_COMPARE(archive->records().size(), 1);
            archive->info();
            QTRY_COMPARE(QDir::fromNativeSeparators(archive->stats()["path"].toString()), dbPath);
            QVERIFY2(projects->saveFile(copy), qPrintable(projects->error()));
            QVERIFY(QFileInfo::exists(dir.filePath("副本/data/history.duckdb")));
            QVERIFY(projects->openFile(entry));
            QVERIFY(device != w.deviceId());
            archive->loadExperiments();
            QTRY_COMPARE(archive->records().size(), 2);
            projects->closeCurrent();
            QVERIFY(!QFileInfo::exists(dir.filePath("history.duckdb")));
            QVERIFY(w.close());
        }
        const auto moved = other.filePath("复制/温度.psproj");
        QVERIFY(QDir().mkpath(other.filePath("复制/data")));
        QVERIFY(QFile::copy(entry, moved));
        QVERIFY(QFile::copy(layoutPath(entry), layoutPath(moved)));
        QVERIFY(copyProjectAssets(QFileInfo(entry).dir(), QFileInfo(moved).dir()));
        QVERIFY(QFile::copy(dbPath, other.filePath("复制/data/history.duckdb")));
        {
            Window w(other.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            w.action("demo");
            w.action("toggle");
            QVERIFY(w.openProject(moved));
            QVERIFY(w.deviceId() != device);
            auto archive = w.findChild<Archive *>();
            archive->recent(60);
            QTRY_VERIFY(!archive->fields().isEmpty());
            archive->setSelectedFields({0});
            QTRY_VERIFY(archive->hasData());
            archive->loadExperiments();
            QTRY_COMPARE(archive->records().size(), 1);
            QCOMPARE(archive->records()[0].toMap()["notes"].toString(), "留档");
            QVERIFY(w.close());
        }
        {
            Window w(other.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            QCOMPARE(w.deviceName(), Device::example().name);
            auto archive = w.findChild<Archive *>();
            archive->recent(60);
            QTRY_VERIFY(!archive->fields().isEmpty());
            archive->setSelectedFields({0});
            QTRY_VERIFY(archive->hasData());
            auto projects = w.findChild<Projects *>();
            projects->closeCurrent();
            const auto db = other.filePath("复制/data/history.duckdb");
            QVERIFY(QFile::rename(db, db + ".saved"));
            QVERIFY(!projects->openFile(moved));
            QVERIFY(projects->error().contains("数据库缺失"));
            QVERIFY(!QFileInfo::exists(db));
            QVERIFY(w.close());
        }
    }
    void independentAcquisition() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto first = dir.filePath("first/first.psproj"), second = dir.filePath("second/second.psproj");
        QString error;
        int samples = 0;
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto projects = w.findChild<Projects *>();
        QVERIFY(projects);
        w.action("demo");
        const int id = w.deviceId();
        QVERIFY(id > 0 && w.running());
        auto channel = w.findChild<Channel *>();
        QVERIFY(channel);
        connect(channel, &Channel::samples, &w, [&](const Batch &batch) {
            if (!batch.isEmpty())
                ++samples;
        });
        QVERIFY(projects->saveFile(first));
        auto copy = readProject(first);
        copy["projectId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
        auto device = copy["device"].toObject();
        device["name"] = "第二台设备";
        device["id"] = id; // Never reuse a database ID provided by an imported file.
        copy["device"] = device;
        QVERIFY(writeProject(second, copy));
        auto table = readProject(pointsPath(first));
        table["projectId"] = copy["projectId"];
        QVERIFY(writeProject(pointsPath(second), table));
        QVERIFY2(projects->openFile(second), qPrintable(projects->error()));
        const int other = w.deviceId();
        QVERIFY(other > 0 && other != id && !w.running());
        QCOMPARE(w.deviceList().size(), 2);
        QVERIFY(!projects->saveFile(first));
        // A conflicting copy must not steal focus from an unrelated open project.
        const auto conflict = dir.filePath("conflict/conflict.psproj");
        auto external = readProject(first);
        external["device"] = device;
        QVERIFY(writeProject(conflict, external));
        QVERIFY(QFile::copy(pointsPath(first), pointsPath(conflict)));
        QVERIFY(!projects->openFile(conflict));
        QCOMPARE(w.deviceId(), other);
        QCOMPARE(w.deviceList().size(), 2);
        w.action("toggle");
        QVERIFY(w.running());
        QVERIFY(projects->openFile(first));
        QCOMPARE(w.deviceId(), id);
        QVERIFY(w.running());
        QVERIFY(projects->openFile(second));
        QCOMPARE(w.deviceId(), other);
        QCOMPARE(w.deviceList().size(), 2);
        QVERIFY(w.running());
        const auto previous = samples;
        QTRY_VERIFY(samples > previous);
        w.action("toggle");
        QVERIFY(!w.running() && !projects->modified());
        projects->closeCurrent();
        QCOMPARE(w.deviceList().size(), 1);
        QCOMPARE(w.deviceId(), id);
        QVERIFY(w.running());
        const auto afterClose = samples;
        QTRY_VERIFY(samples > afterClose);
        w.action("toggle");
    }

    void autoRestoreByFolder() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto first = dir.filePath("A/A.psproj"), second = dir.filePath("B/B.psproj");
        QString error;
        QJsonObject config;
        int a, b;
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            auto projects = w.findChild<Projects *>();
            QVERIFY(projects);
            w.action("demo");
            w.action("toggle");
            a = w.deviceId();
            QVERIFY(projects->saveFile(first));
            config = readProject(first);
            w.action("createBoard");
            QCOMPARE(w.pageIndex(), 1);
            w.action("demo");
            w.action("toggle");
            b = w.deviceId();
            QVERIFY(projects->saveFile(second));
            w.go(3);
            QVERIFY(w.choose(a));
            QCOMPARE(w.pageIndex(), 1);
            QCOMPARE(readProject(layoutPath(first))["startupPage"].toString(), "dashboard");
            QCOMPARE(readProject(layoutPath(second))["startupPage"].toString(), "experiments");
            QVERIFY(w.navigate(b, 2));
            QCOMPARE(w.pageIndex(), 2);
            QVERIFY(w.choose(a));
            QCOMPARE(w.pageIndex(), 1);
            QVERIFY(!projects->modified());
            QCOMPARE(readProject(first), config);
            QVERIFY(w.close());
        }
        // The layout file takes precedence over the local session cache.
        auto layout = readProject(layoutPath(first));
        layout["startupPage"] = "storage";
        QVERIFY(writeProject(layoutPath(first), layout));
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            QCOMPARE(w.deviceId(), a);
            QCOMPARE(w.pageIndex(), 4);
            QVERIFY(w.choose(b));
            QCOMPARE(w.pageIndex(), 2);
            QVERIFY(w.choose(a));
            w.go(1);
            auto projects = w.findChild<Projects *>();
            QVERIFY(projects);
            projects->closeCurrent();
            QCOMPARE(w.deviceId(), b);
            QCOMPARE(readProject(layoutPath(first))["startupPage"].toString(), "dashboard");
            QCOMPARE(readProject(first), config);
        }
        // Transfer the entry, its index and HMI sources to an empty data directory.
        QTemporaryDir fresh;
        const auto moved = fresh.filePath("移动工程/A.psproj");
        QVERIFY(QDir().mkdir(fresh.filePath("移动工程")));
        QVERIFY(QFile::copy(first, moved));
        QVERIFY(QFile::copy(layoutPath(first), layoutPath(moved)));
        QVERIFY(copyProjectAssets(QFileInfo(first).dir(), QFileInfo(moved).dir()));
        Window w(fresh.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        QVERIFY(w.openProject(moved));
        QCOMPARE(w.pageIndex(), 1);
        QVERIFY(!w.running());
        auto projects = w.findChild<Projects *>();
        QVERIFY(projects);
        projects->closeCurrent();
        QVERIFY(QFile::remove(layoutPath(moved)));
        QVERIFY(w.openProject(moved));
        QCOMPARE(w.pageIndex(), 0);
        QVERIFY(!w.findChild<Panels *>()->available());
        w.go(3);
        projects->closeCurrent();
        QCOMPARE(readProject(layoutPath(moved))["startupPage"].toString(), "experiments");
    }

    void splitPages() {
        QTemporaryDir dir;
        ProjectFiles state;
        state.device = Device::example();
        QString error;
        const auto entry = dir.filePath("Machine/Machine.psproj");
        const QDir root = QFileInfo(entry).dir();
        auto board = [](const QString &name, const QString &text) {
            return QJsonObject{{"name", name},
                               {"tiles", QJsonArray{QJsonObject{{"kind", "note"}, {"text", text}}}}};
        };
        auto panel = [](const QString &name, int n) {
            return QJsonObject{{"name", name},
                               {"source", QString("import QtQuick\nItem { width: %1 }\n").arg(n)}};
        };
        const auto first = board("频率/转速", "A"), second = board("频率:转速", "B");
        auto dashboards = QJsonArray{first, second, board("CON", "C")};
        state.dashboard = {{"version", 1}, {"selected", 1}, {"pages", dashboards}};
        state.qml = {{"selected", 4}, {"interfaces", QJsonArray{panel("Line.qml", 1), panel("Line.qml", 2)}}};
        QVERIFY2(state.create(entry, error), qPrintable(error));
        const auto index = readProject(layoutPath(entry));
        QCOMPARE(index["version"].toInt(), 2);
        const auto paths = index["dashboard"]["pages"].toArray();
        QCOMPARE(paths.size(), 3);
        QCOMPARE(paths[0].toString(), "HMI/频率_转速.json");
        QCOMPARE(paths[1].toString(), "HMI/频率_转速-2.json");
        QCOMPARE(paths[2].toString(), "HMI/_CON.json");
        const auto qmls = index["qml"]["interfaces"].toArray();
        QCOMPARE(qmls.size(), 2);
        QVERIFY(qmls[0].toString() != qmls[1].toString());
        QVERIFY(!QJsonDocument(index).toJson().contains("import QtQuick"));
        const auto screen = root.filePath(qmls[1].toString());
        const auto saved = readProject(screen);
        QCOMPARE(saved["qml"].toString(), "qml/Line-2.qml");
        QVERIFY(!saved.contains("source"));
        QCOMPARE(readState(entry).dashboard, state.dashboard);
        QCOMPARE(readState(entry).qml, state.qml);
        const auto firstPath = root.filePath(paths[0].toString());
        const auto secondPath = root.filePath(paths[1].toString());
        QFile formatted(secondPath);
        QVERIFY(formatted.open(QIODevice::Append));
        QVERIFY(formatted.write("\n\n") == 2);
        formatted.close();
        // Changing one page outside the application must not be silently undone.
        QVERIFY(!state.save(entry, true, error));
        QVERIFY2(state.read(entry, error), qPrintable(error));
        const auto length = QFileInfo(secondPath).size();
        dashboards[0] = board("频率/转速", "changed");
        state.dashboard["pages"] = dashboards;
        QVERIFY2(state.save(entry, true, error), qPrintable(error));
        QCOMPARE(QFileInfo(secondPath).size(), length);
        QCOMPARE(readProject(firstPath)["tiles"][0]["text"].toString(), "changed");
        QCOMPARE(readProject(layoutPath(entry)), index);
        auto external = readProject(secondPath);
        external["name"] = "手动修改";
        QVERIFY(writeProject(secondPath, external));
        QVERIFY(!state.save(entry, false, error));
        QCOMPARE(readProject(secondPath), external);
        QVERIFY2(state.read(entry, error), qPrintable(error));
        QCOMPARE(state.dashboard["pages"][1]["name"].toString(), "手动修改");
        const auto duplicate = dir.filePath("Clone/Clone.psproj");
        QVERIFY2(state.create(duplicate, error), qPrintable(error));
        QCOMPARE(readState(duplicate).qml, state.qml);
        QCOMPARE(readState(duplicate).dashboard, state.dashboard);
        QVERIFY(state.uuid != index["projectId"].toString());

        // References must be unique, regular project-local files of the right type.
        ProjectFiles invalid;
        for (const auto &bad :
             {"../Line.qml", "qml/../Line.qml", "qml/missing.qml", "qml/Line.qml", "qml/C:/Line.qml"}) {
            auto broken = saved;
            broken["qml"] = bad;
            QVERIFY(writeProject(screen, broken));
            QVERIFY(!invalid.read(entry, error));
        }
        QVERIFY(writeProject(screen, saved));
        auto view = index;
        auto group = view["dashboard"].toObject();
        group["pages"] = QJsonArray{paths[0].toString(), paths[0].toString()};
        view["dashboard"] = group;
        QVERIFY(writeProject(layoutPath(entry), view));
        QVERIFY(!invalid.read(entry, error));
        group["pages"] = QJsonArray{"HMI/../layout.json"};
        view["dashboard"] = group;
        QVERIFY(writeProject(layoutPath(entry), view));
        QVERIFY(!invalid.read(entry, error));
    }

    void splitLegacyLayoutOnSave() {
        QTemporaryDir dir;
        const auto file = dir.filePath("可迁移/可迁移.psproj");
        ProjectFiles state;
        state.device = Device::example();
        QString error;
        QVERIFY2(state.create(file, error), qPrintable(error));
        const auto original = readProject(file);
        const QDir folder = QFileInfo(file).dir();
        QVERIFY(folder.mkdir("widgets"));
        QFile oldWidget(folder.filePath("widgets/local.qml"));
        QVERIFY(oldWidget.open(QIODevice::WriteOnly));
        const QByteArray code("import QtQuick\nItem { objectName: 'custom' }");
        QCOMPARE(oldWidget.write(code), code.size());
        oldWidget.close();
        const QJsonObject tile{
            {"kind", "qml"}, {"widget", "local.qml"}, {"key", state.device.groups[0].points[0].key}};
        const QJsonObject page{{"name", "仪表"}, {"tiles", QJsonArray{tile}}};
        state.dashboard = {{"version", 1}, {"selected", 0}, {"pages", QJsonArray{page}}};
        state.qml = {{"selected", 0},
                     {"components", true},
                     {"interfaces",
                      QJsonArray{QJsonObject{{"name", "Test.qml"}, {"source", QString::fromUtf8(code)}}}}};
        const auto legacy = state.layout();
        QVERIFY(writeProject(layoutPath(file), legacy));
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        QVERIFY(w.openProject(file));
        auto projects = w.findChild<Projects *>();
        projects->check();
        QCOMPARE(readProject(layoutPath(file)), legacy);
        QVERIFY2(projects->saveFile(file), qPrintable(projects->error()));
        QCOMPARE(readProject(file), original);
        QCOMPARE(readProject(layoutPath(file))["version"].toInt(), 2);
        QCOMPARE(readState(file).qml, state.qml);
        for (const auto &path : {"HMI/widgets/local.qml", "HMI/qml/Test.qml", "widgets/local.qml"}) {
            QFile copy(folder.filePath(path));
            QVERIFY(copy.open(QIODevice::ReadOnly));
            QCOMPARE(copy.readAll(), code);
        }
        QVERIFY(QFileInfo::exists(folder.filePath("HMI/仪表.json")));
        QVERIFY(w.close());
    }

    void pointToolsAutoSave() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto projects = w.findChild<Projects *>();
        QVERIFY(projects);
        w.action("demo");
        w.action("toggle");
        const auto first = w.deviceId();
        const auto path = dir.filePath("A/A.psproj");
        QVERIFY(projects->saveFile(path));
        const auto initial = readState(path);
        Operations op(&w);
        Gateway server(nullptr, [&](QString tool, QJsonObject args, Reply r) { op.call(tool, args, r); });
        QVERIFY2(server.start(false, 0, 0, true, error), qPrintable(error));
        QNetworkAccessManager net;
        auto call = [&](const QString &name, const QJsonObject &args) {
            QNetworkRequest request{QUrl("http://127.0.0.1:" + QString::number(server.port(true)) + "/mcp")};
            request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            request.setTransferTimeout(3000);
            QJsonObject rpc{{"jsonrpc", "2.0"},
                            {"id", 1},
                            {"method", "tools/call"},
                            {"params", QJsonObject{{"name", name}, {"arguments", args}}}};
            auto reply = net.post(request, QJsonDocument(rpc).toJson());
            QEventLoop loop;
            connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            const auto result = QJsonDocument::fromJson(reply->readAll()).object().value("result");
            const auto text = result["content"][0]["text"].toString();
            error = result["isError"].toBool(true) ? (text.isEmpty() ? "MCP 请求失败" : text) : QString();
            reply->deleteLater();
            return QJsonDocument::fromJson(text.toUtf8());
        };
        const QJsonObject listArgs{{"device_id", first}};
        const auto row = call("list_registers", listArgs).array().at(0);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const QJsonObject point{{"register_id", row["register_id"]}};
        const auto before = call("get_register_edit_snapshot", point).object();
        QVERIFY(before["expected"].isString());
        auto update = point;
        update["expected"] = before["expected"];
        update["alias"] = "已修改";
        call("update_register", update);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(readState(path).device.groups.first().points.first().name, "已修改");
        update.remove("alias");
        call("delete_register", update);
        QVERIFY(error.contains("变更"));
        QCOMPARE(readState(path).device.groups.first().points.size(), 4);
        update["expected"] = call("get_register_edit_snapshot", point).object()["expected"];
        w.action("demo");
        w.action("toggle");
        const auto second = w.deviceId();
        const auto other = dir.filePath("B/B.psproj");
        QVERIFY(projects->saveFile(other));
        const auto unchanged = readProject(other);
        call("delete_register", update);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(readState(path).device.groups.first().points.size(), 3);
        call("create_register", {{"group_id", row["group_id"]},
                                 {"start_address", row["address"]},
                                 {"alias", "重新添加"},
                                 {"data_type", "uint16"},
                                 {"unit", "Hz"},
                                 {"factor", 0.1},
                                 {"decimals", 1}});
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto saved = readState(path);
        QCOMPARE(saved.device.groups.first().points.size(), 4);
        QCOMPARE(saved.device.groups.first().points.last().name, "重新添加");
        QCOMPARE(saved.device.groups.first().points.last().factor, 0.1);
        QCOMPARE(saved.dashboard, initial.dashboard);
        QCOMPARE(readProject(other), unchanged);
        QCOMPARE(w.deviceId(), second);
        QVERIFY(w.choose(first));
        QVERIFY(!projects->modified());
        projects->closeCurrent();
        QVERIFY(!projects->isOpen(first));
        QVERIFY2(projects->openFile(path), qPrintable(projects->error()));
        QCOMPARE(call("list_registers", listArgs).array().last()["name"].toString(), "重新添加");
        QVERIFY(projects->prepareExit());
    }

    void saveOnClose() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto projects = w.findChild<Projects *>();
        auto board = w.findChild<Board *>();
        QVERIFY(projects && board);
        w.action("demo");
        w.action("toggle");
        projects->closeCurrent();
        QVERIFY(w.deviceList().isEmpty());
        QVERIFY(!projects->recent().isEmpty());
        const auto path = projects->recent().first();
        QVERIFY(projects->openFile(path));
        board->edit();
        board->move(0, 1);
        board->setDraftName("关窗保存");
        w.go(2);
        QVERIFY(w.close());
        const auto saved = readState(path);
        QCOMPARE(saved.dashboard["pages"][0]["name"].toString(), "关窗保存");
        QCOMPARE(saved.dashboard, board->projectData());
        QCOMPARE(saved.page, 2);
    }

    void protectExternalLayout() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto projects = w.findChild<Projects *>();
        QVERIFY(projects);
        w.action("demo");
        w.action("toggle");
        auto path = dir.filePath("测试/测试.psproj");
        QVERIFY(projects->saveFile(path));
        const auto original = readProject(path);
        auto view = readProject(layoutPath(path));
        view["startupPage"] = "history";
        QVERIFY(writeProject(layoutPath(path), view));
        w.go(3);
        projects->check();
        QVERIFY(projects->modified());
        QVERIFY(!projects->prepareExit());
        const auto id = w.deviceId();
        projects->closeCurrent();
        QCOMPARE(w.deviceId(), id);
        QVERIFY(!projects->saveFile(path));
        QVERIFY(!projects->openFile(path));
        QCOMPARE(readProject(path), original);
        QCOMPARE(readProject(layoutPath(path)), view);
    }

    void badProjectsAreIsolated() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto good = dir.filePath("good/good.psproj"), bad = dir.filePath("bad/bad.psproj");
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto projects = w.findChild<Projects *>();
        auto board = w.findChild<Board *>();
        QVERIFY(projects && board);
        w.action("demo");
        w.action("toggle");
        QVERIFY(projects->saveFile(good));
        const int id = w.deviceId();
        const auto points = board->points();
        const auto original = readProject(good);
        auto candidate = original;
        candidate["projectId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVERIFY(QDir().mkdir(dir.filePath("bad")));
        QFile truncated(bad);
        QVERIFY(truncated.open(QIODevice::WriteOnly));
        QCOMPARE(truncated.write("{"), 1);
        truncated.close();
        QVERIFY(!projects->openFile(bad));
        auto pointsFile = readProject(pointsPath(good));
        pointsFile["projectId"] = candidate["projectId"];
        QVERIFY(writeProject(pointsPath(bad), pointsFile));
        QList<QJsonObject> invalid;
        for (auto field : {"device", "layout", "version"}) {
            auto broken = candidate;
            if (QString(field) == "version")
                broken[field] = -1;
            else
                broken[field] = QJsonObject{{"name", ""}, {"selected", -1}};
            invalid << broken;
        }
        for (const auto &broken : invalid) {
            QVERIFY(writeProject(bad, broken));
            QVERIFY(!projects->openFile(bad));
            QVERIFY(!projects->error().isEmpty());
            QCOMPARE(w.deviceId(), id);
            QCOMPARE(w.deviceList().size(), 1);
            QCOMPARE(projects->recent().size(), 1);
            QCOMPARE(board->points(), points);
            QCOMPARE(board->projectData(), readState(good).dashboard);
            QCOMPARE(readProject(good), original);
        }
        QVERIFY(writeProject(bad, candidate));
        const auto view = readProject(layoutPath(good));
        for (auto field : {"dashboard", "qml", "projectId"}) {
            auto broken = view;
            if (QString(field) != "projectId") {
                broken["projectId"] = candidate["projectId"];
                broken[field] = QJsonObject{{"selected", -1}};
            }
            QVERIFY(writeProject(layoutPath(bad), broken));
            QVERIFY(!projects->openFile(bad));
            QCOMPARE(w.deviceId(), id);
            QCOMPARE(w.deviceList().size(), 1);
            QCOMPARE(readProject(layoutPath(bad)), broken);
        }
        QVERIFY(QFile::remove(layoutPath(bad)));
        QVERIFY2(projects->openFile(bad), qPrintable(projects->error()));
        QVERIFY(w.deviceId() != id);
        QCOMPARE(w.deviceList().size(), 2);
    }
};

QTEST_MAIN(ProjectsTests)
#include "projects_tests.moc"
