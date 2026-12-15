#include "panels.h"
#include <QAbstractButton>
#include <QApplication>
#include <QMessageBox>
#include <QQuickStyle>
#include <QtTest>

using namespace ps;

namespace {
const QString readout = "import QtQuick\n"
                        "Rectangle {\n"
                        "  objectName: 'testDisplay'\n"
                        "  property string valueText: probe.points[0].display\n"
                        "  property string unitText: probe.points[0].unit\n"
                        "  property bool valid: probe.points[0].valid\n"
                        "  property bool live: probe.online\n"
                        "  property string keyed: probe.byKey[probe.points[0].key].raw\n"
                        "  property string byAddress: probe.byAddress['12288'].raw\n"
                        "  property string named: probe.byName[probe.points[0].name].raw\n"
                        "  function request() { probe.requestWrite(probe.points[0].key) }\n"
                        "}\n";
QJsonObject project(const QString &source = readout) {
    return {{"selected", 3},
            {"interfaces", QJsonArray{QJsonObject{{"name", "Test.qml"}, {"source", source}}}}};
}
Device example(int id = 1) {
    Device d = Device::example();
    d.id = id;
    d.transport = "tcp";
    return d;
}
struct DialogReplies {
    QTimer timer;
    QMessageBox::StandardButton next = QMessageBox::Cancel;
    int count = 0;
    DialogReplies() {
        QObject::connect(&timer, &QTimer::timeout, &timer, [this] {
            auto dlg = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!dlg)
                return;
            ++count;
            if (auto choice = dlg->button(next))
                choice->click();
            else
                dlg->reject();
        });
        timer.start(10);
    }
};
} // namespace
class PanelsTests : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { QQuickStyle::setStyle("Basic"); }
    void portableFormat() {
        QVERIFY(Panels::validate({}));
        QVERIFY(Panels::validate(project()));
        QVERIFY(!Panels::validate(project(" ")));
        auto invalid = project();
        invalid["selected"] = 4;
        QVERIFY(!Panels::validate(invalid));
        invalid["selected"] = -1;
        QVERIFY(!Panels::validate(invalid));
        invalid["selected"] = 0;
        invalid["interfaces"] = "invalid";
        QVERIFY(!Panels::validate(invalid));
        QTemporaryDir dir;
        QWidget window;
        Panels panels(dir.path(), &window);
        panels.setDevice(example());
        QCOMPARE(panels.current(), 0);
        QCOMPARE(panels.names().size(), 3);
        QVERIFY(!panels.loaded());
        QJsonObject data = project();
        auto entry = data["interfaces"].toArray().first().toObject();
        entry["path"] = "C:/nonexistent/Test.qml";
        data["interfaces"] = QJsonArray{entry};
        // No host is attached. Loading project metadata must not instantiate a dashboard.
        panels.setProjectData(data);
        QVERIFY(!panels.loaded());
        QCOMPARE(panels.projectData(), project());
        panels.setProjectData({});
        QCOMPARE(panels.names().size(), 3);
        QCOMPARE(panels.current(), 0);
    }
    void exampleAvailability() {
        QTemporaryDir dir;
        QWidget window;
        QJsonObject exported;
        {
            Panels panels(dir.path(), &window);
            QVERIFY(!panels.availableFor(0));
            for (int i : {1, 2}) {
                QVERIFY(!panels.availableFor(i));
                panels.setDevice(example(i));
                QVERIFY(!panels.available());
                const QJsonObject data{{"selected", i}, {"interfaces", QJsonArray{}}};
                QVERIFY(Panels::validate(data));
                panels.setProjectData(data);
                QVERIFY(panels.available());
                QCOMPARE(panels.projectData(), data);
                panels.select(0);
                QVERIFY(panels.available());
                exported = panels.projectData();
                QCOMPARE(exported["example"].toInt(), i);
                QVERIFY(Panels::validate(exported));
            }
            QVERIFY(panels.availableFor(1));
        }
        Panels reopened(dir.path(), &window);
        QVERIFY(reopened.availableFor(1));
        QVERIFY(reopened.availableFor(2));
        QVERIFY(!reopened.availableFor(3));
        reopened.setDevice(example(2));
        QVERIFY(reopened.available());
        QCOMPARE(reopened.current(), 0);
        QCOMPARE(reopened.projectData(), exported);
        reopened.setDevice(example(3));
        QVERIFY(!reopened.available());
        reopened.setProjectData(exported);
        QVERIFY(reopened.available());
        reopened.setDevice(example(1));
        QVERIFY(reopened.availableFor(3));
        reopened.setProjectData({});
        QVERIFY(!reopened.available());
        reopened.setDevice(example(2));
        QVERIFY(!reopened.availableFor(1));
        exported["example"] = 3;
        QVERIFY(!Panels::validate(exported));
    }
    void fileImportAndAvailability() {
        QTemporaryDir dir;
        QWidget window;
        QQuickItem host;
        DialogReplies dialogs;
        const auto path = dir.filePath("Test.qml");
        auto writeSource = [&](const QString &source) {
            QFile file(path);
            const auto bytes = source.toUtf8();
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(writeSource(readout));
        {
            Panels panels(dir.path(), &window);
            panels.setDevice(example());
            QVERIFY(!panels.importFromFile(path));
            QVERIFY(!panels.error().isEmpty());
            QCOMPARE(dialogs.count, 0);
            panels.attach(&host);
            QVERIFY(!panels.importFromFile(path));
            QCOMPARE(dialogs.count, 1);
            QVERIFY(!panels.available());
            QCOMPARE(panels.current(), 0);
            QVERIFY(host.childItems().isEmpty());
            dialogs.next = QMessageBox::Yes;
            QVERIFY2(panels.importFromFile(path), qPrintable(panels.error()));
            QVERIFY(panels.available());
            QVERIFY(panels.error().isEmpty());
            QCOMPARE(panels.projectData(), project());
            QCOMPARE(host.childItems().size(), 1);
            QPointer<QQuickItem> original = host.childItems().first();
            dialogs.next = QMessageBox::Cancel;
            QVERIFY(writeSource(readout + "// changed"));
            QVERIFY(!panels.importFromFile(path));
            QVERIFY(!panels.error().isEmpty());
            dialogs.next = QMessageBox::Yes;
            QVERIFY(writeSource("import QtQuick\nItem {"));
            QVERIFY(!panels.importFromFile(path));
            QVERIFY(!panels.error().isEmpty());
            QVERIFY(!panels.importFromFile(dir.filePath("Missing.qml")));
            QVERIFY(!original.isNull());
            QCOMPARE(panels.projectData(), project());
            QCOMPARE(panels.current(), 3);
            panels.setDevice(example(2));
            QVERIFY(!panels.available());
            QVERIFY(panels.availableFor(1));
        }
        Panels reopened(dir.path(), &window);
        QVERIFY(reopened.availableFor(1));
        reopened.setDevice(example());
        reopened.attach(&host);
        QVERIFY(reopened.loaded());
        reopened.remove();
        QVERIFY(!reopened.available());
        QCOMPARE(reopened.current(), 0);
        reopened.setDevice(example(2));
        QVERIFY(!reopened.availableFor(1));
        reopened.select(1);
        QVERIFY(reopened.available());
        QVERIFY(writeSource(readout));
        QVERIFY(reopened.importFromFile(path));
        reopened.remove();
        QVERIFY(reopened.available());
        QCOMPARE(reopened.current(), 0);
        reopened.remove();
        QVERIFY(!reopened.available());
    }
    void livePanel() {
        QTemporaryDir dir;
        QWidget window;
        QQuickItem host;
        host.setSize({860, 420});
        DialogReplies dialogs;
        Panels panels(dir.path(), &window);
        auto d = example();
        panels.setDevice(d);
        panels.attach(&host);
        panels.setProjectData(project());
        QCOMPARE(dialogs.count, 1);
        QVERIFY(!panels.loaded());
        QVERIFY(host.childItems().isEmpty());
        QVERIFY(!panels.error().isEmpty());
        dialogs.next = QMessageBox::Yes;
        panels.select(3);
        QCOMPARE(dialogs.count, 2);
        QVERIFY2(panels.loaded(), qPrintable(panels.error()));
        QVERIFY(panels.external());
        QCOMPARE(host.childItems().size(), 1);
        QPointer<QQuickItem> item = host.childItems().first();
        QCOMPARE(item->objectName(), "testDisplay");
        QCOMPARE(item->size(), host.size());
        host.setSize({1020, 540});
        QCOMPARE(item->size(), host.size());
        QVERIFY(!item->property("valid").toBool());
        QSignalSpy requests(&panels, &Panels::writeRequested);
        QVERIFY(QMetaObject::invokeMethod(item, "request"));
        QCoreApplication::processEvents();
        QVERIFY(requests.isEmpty());

        const auto group = d.groups.first();
        const auto point = group.points.first();
        QHash<QString, Reading> latest;
        latest[point.key] = decode(d, group, point, {583}, 1000);
        panels.refresh(latest, true, true, {0}, true);
        QVERIFY(item->property("valid").toBool());
        QCOMPARE(item->property("valueText").toString(), "58.3");
        QCOMPARE(item->property("unitText").toString(), "Hz");
        QCOMPARE(item->property("keyed").toString(), "583");
        QCOMPARE(item->property("byAddress").toString(), "583");
        QCOMPARE(item->property("named").toString(), "583");
        QVERIFY(QMetaObject::invokeMethod(item, "request"));
        QCoreApplication::processEvents();
        QVERIFY(requests.isEmpty());
        panels.refresh(latest, true, true, {}, true);
        QVERIFY(QMetaObject::invokeMethod(item, "request"));
        QTRY_COMPARE(requests.size(), 1);
        QCOMPARE(requests.first().first().toString(), point.key);
        dialogs.next = QMessageBox::Cancel;
        panels.reload();
        QCOMPARE(dialogs.count, 2);
        QVERIFY(item.isNull());
        QVERIFY(panels.loaded());
        QCOMPARE(host.childItems().first()->property("valueText").toString(), "58.3");
        panels.setDevice(example(2));
        QVERIFY(!panels.external());
        QVERIFY(!panels.loaded());
        QCOMPARE(panels.current(), 0);
        QCOMPARE(panels.names().size(), 3);
        panels.setDevice(d);
        QCOMPARE(panels.current(), 3);
        QCOMPARE(dialogs.count, 2);
        QVERIFY(panels.loaded());
        QVERIFY(!host.childItems().first()->property("valid").toBool());
        panels.remove();
        QCOMPARE(dialogs.count, 3);
        QVERIFY(panels.loaded());
        dialogs.next = QMessageBox::Yes;
        panels.remove();
        QCOMPARE(dialogs.count, 4);
        QVERIFY(host.childItems().isEmpty());
        QCOMPARE(panels.current(), 0);
        QCOMPARE(panels.names().size(), 3);
    }
    void invalidComponent() {
        QTemporaryDir dir;
        QWidget window;
        QQuickItem host;
        DialogReplies dialogs;
        dialogs.next = QMessageBox::Yes;
        Panels panels(dir.path(), &window);
        panels.setDevice(example());
        panels.attach(&host);
        for (const auto &source :
             QStringList{"import QtQuick\nRectangle {", "import QtQuick\nWindow {visible:false}"}) {
            panels.setProjectData(project(source));
            QVERIFY(!panels.loaded());
            QVERIFY(!panels.error().isEmpty());
            QVERIFY(host.childItems().isEmpty());
            panels.select(0);
            QCOMPARE(panels.current(), 0);
            QVERIFY(panels.error().isEmpty());
        }
        QCOMPARE(dialogs.count, 2);
        panels.setProjectData(project());
        QVERIFY2(panels.loaded(), qPrintable(panels.error()));
        dialogs.next = QMessageBox::Cancel;
        panels.setProjectData(project(readout + "// changed"));
        QVERIFY(!panels.loaded());
        QCOMPARE(dialogs.count, 4);
    }
    void bundledPanels() {
        QTemporaryDir dir;
        QWidget window;
        QQuickItem host;
        host.setSize({840, 480});
        Panels panels(dir.path(), &window);
        panels.setDevice(example());
        panels.attach(&host);
        panels.select(1);
        QVERIFY2(panels.loaded(), qPrintable(panels.error()));
        QCOMPARE(host.childItems().first()->objectName(), "driveConsole");
        panels.select(2);
        QVERIFY2(panels.loaded(), qPrintable(panels.error()));
        QCOMPARE(host.childItems().first()->objectName(), "pointOverview");
        QVERIFY(!panels.external());
        panels.detach();
        QVERIFY(host.childItems().isEmpty());
        QVERIFY(!panels.loaded());
    }
};
QTEST_MAIN(PanelsTests)
#include "panels_tests.moc"
