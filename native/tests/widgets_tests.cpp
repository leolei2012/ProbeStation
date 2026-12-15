#include "board.h"
#include "projects.h"
#include "projectfixture.h"
#include "widgets.h"
#include "window.h"
#include <QAbstractButton>
#include <QAction>
#include <QMessageBox>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QtTest>

using namespace ps;

namespace {
QQuickItem *item(QQuickItem *root, const QString &name) {
    if (!root || !root->isVisible())
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (auto child : root->childItems())
        if (auto found = item(child, name))
            return found;
    return nullptr;
}

QPoint center(QQuickItem *target) {
    return target->mapToScene(target->boundingRect().center()).toPoint();
}

bool click(QQuickWidget *surface, const QString &name) {
    // Qt Quick can mark the new buttons visible before RowLayout has reassigned their positions.
    // Force a frame before hit-testing the command, especially after a programmatic layout change.
    if (surface->grabFramebuffer().isNull())
        return false;
    // Popups live under the window overlay, outside the main QML root.
    auto button = item(surface->quickWindow()->contentItem(), name);
    if (!button || !button->isEnabled() || !surface->rect().contains(center(button)))
        return false;
    QTest::mouseClick(surface, Qt::LeftButton, Qt::NoModifier, center(button));
    return true;
}

void checkReorder(QQuickWidget *surface, Board *board, bool cancel) {
    auto scene = surface->quickWindow()->contentItem();
    auto dashboard = item(scene, "dashboard");
    QPointer<QQuickItem> first = item(scene, "dashboardTile0");
    QPointer<QQuickItem> second = item(scene, "dashboardTile1");
    auto handle = item(scene, "boardDrag0");
    QVERIFY(first && second && dashboard && handle);
    auto content = item(first, "widgetContent");
    QVERIFY(content && !content->childItems().isEmpty());
    QPointer<QQuickItem> component = content->childItems().first();
    const auto before = board->tiles();
    const QPoint start = center(handle);
    const QPoint target = center(second);
    const auto origin = first->position();
    const auto destination = second->position();
    QSignalSpy shifts(second, &QQuickItem::xChanged);
    QTest::mousePress(surface, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(surface, target);
    QCOMPARE(dashboard->property("targetTile").toInt(), 1);
    auto hint = item(scene, "boardDropHint");
    QVERIFY(hint);
    QCOMPARE(hint->position(), destination);
    QCOMPARE(hint->size(), first->size());
    QVERIFY((center(handle) - target).manhattanLength() < 8);
    QTRY_COMPARE(second->position(), origin);
    QVERIFY(shifts.size() > 1); // The neighbour slid across several frames.
    QCOMPARE(board->tiles(), before);
    if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
        QVERIFY(surface->grabFramebuffer().save("widgets-drag.png"));

    QSignalSpy landing(first, &QQuickItem::xChanged);
    if (cancel)
        QTest::keyClick(surface, Qt::Key_Escape);
    QTest::mouseRelease(surface, Qt::LeftButton, Qt::NoModifier, target);
    QVERIFY(!item(scene, "boardDropHint"));
    QVERIFY(first && second);
    auto expected = before;
    if (!cancel)
        expected.move(0, 1);
    QCOMPARE(board->tiles(), expected); // Saving immediately must observe the new order.
    QTRY_COMPARE(first->position(), cancel ? origin : destination);
    QTRY_COMPARE(second->position(), cancel ? destination : origin);
    QTRY_COMPARE(first->scale(), 1.0);
    QVERIFY(landing.size() > 1);
    QCOMPARE(item(scene, cancel ? "dashboardTile0" : "dashboardTile1"), first.data());
    QVERIFY(component && component->parentItem() == item(first, "widgetContent"));
}

void checkWideDrop(QQuickWidget *surface, Board *board) {
    auto scene = surface->quickWindow()->contentItem();
    auto handle = item(scene, "boardDrag0");
    QPointer<QQuickItem> wide = item(scene, "dashboardTile0");
    auto last = item(scene, "dashboardTile3");
    QVERIFY(handle && wide && last && wide->width() > last->width());
    const auto before = board->tiles();
    const auto from = center(handle);
    const auto to = center(last);
    QVERIFY(to.y() > from.y() && surface->rect().contains(to));
    QTest::mousePress(surface, Qt::LeftButton, Qt::NoModifier, from);
    for (int step = 1; step <= 8; ++step) {
        QTest::mouseMove(surface, from + (to - from) * step / 8);
        QTest::qWait(16);
    }
    auto hint = item(scene, "boardDropHint");
    QVERIFY(hint);
    QCOMPARE(hint->size(), wide->size());
    const auto slot = hint->position();
    QVERIFY(slot.y() > 0);
    QCOMPARE(board->tiles(), before);
    QTest::mouseRelease(surface, Qt::LeftButton, Qt::NoModifier, to);
    QVERIFY(wide);
    QCOMPARE(board->tiles().last(), before.first());
    QTRY_COMPARE(wide->position(), slot);
    QCOMPARE(item(scene, "dashboardTile3"), wide.data());
    board->move(3, 0);
    QCOMPARE(board->tiles(), before);
}

void resizeTile(QQuickWidget *surface, QPoint from, QPoint to) {
    auto scene = surface->quickWindow()->contentItem();
    auto dashboard = item(scene, "dashboard");
    QVERIFY(dashboard);
    auto handle = item(scene, "boardResize0");
    QTest::mousePress(surface, Qt::LeftButton, Qt::NoModifier, from);
    const bool pressed = handle->property("pressed").toBool();
    for (int step = 1; step <= 8; ++step) {
        QTest::mouseMove(surface, from + (to - from) * step / 8);
        QTest::qWait(16);
    }
    QTest::qWait(35);
    const int target = dashboard->property("resizeSpan").toInt();
    QTest::mouseRelease(surface, Qt::LeftButton, Qt::NoModifier, to);
    QVERIFY(pressed);
    QCOMPARE(target, 2);
}

void verifyWidgets(Window &window, bool running) {
    auto board = window.findChild<Board *>();
    auto surface = window.findChild<QQuickWidget *>("workbench");
    QVERIFY(board && surface);
    const auto specs = board->tiles();
    QCOMPARE(specs.size(), 4);
    QSet<QObject *> instances;
    for (int i = 0; i < specs.size(); ++i) {
        const auto spec = specs.at(i).toMap();
        const auto key = spec.value("key").toString();
        const auto tile = "dashboardTile" + QString::number(i);
        QTRY_VERIFY(item(item(surface->rootObject(), tile), "widgetHost"));
        auto host = item(item(surface->rootObject(), tile), "widgetHost");
        QCOMPARE(host->property("fileName").toString(), spec.value("widget").toString());
        QCOMPARE(host->property("pointKey").toString(), key);
        QTRY_VERIFY2(host->property("loaded").toBool(), qPrintable(host->property("problem").toString()));
        QVERIFY(host->property("problem").toString().isEmpty());
        auto content = item(host, "widgetContent");
        QVERIFY(content);
        QTRY_COMPARE(content->childItems().size(), 1);
        auto root = content->childItems().first();
        QTRY_VERIFY(root->width() > 0 && root->height() > 0);
        QCOMPARE(root->size(), content->size());
        auto context = QQmlEngine::contextForObject(root);
        QVERIFY(context && context->engine() != surface->engine());
        auto data = context->contextProperty("tileData").value<QObject *>();
        QVERIFY(data && !instances.contains(data));
        instances.insert(data);
        QCOMPARE(data->property("minimum").toDouble(), spec.value("minimum").toDouble());
        QCOMPARE(data->property("maximum").toDouble(), spec.value("maximum").toDouble());
        QTRY_COMPARE(data->property("online").toBool(), running);
        if (running) {
            QTRY_VERIFY(data->property("valid").toBool());
            auto reading = board->values().value(key).toMap();
            QCOMPARE(data->property("address").toInt(), reading.value("address").toInt());
            QCOMPARE(data->property("raw").toString(), reading.value("raw").toString());
            QCOMPARE(data->property("value").toDouble(), reading.value("physical").toDouble());
        }
    }
}
} // namespace

class WidgetsTests : public QObject {
    Q_OBJECT
  private slots:
    void customComponent() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkdir("widgets"));
        Window window(dir.path());
        QString error;
        QVERIFY2(window.initialize(error), qPrintable(error));
        window.show();
        window.action("demo");
        window.action("createBoard");
        auto library = window.findChild<Widgets *>();
        auto board = window.findChild<Board *>();
        auto surface = window.findChild<QQuickWidget *>("workbench");
        QVERIFY(library && board && surface);
        const QString name = "TestPoint.qml";
        QFile file(dir.filePath("widgets/" + name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("import QtQuick\nItem { property real high: tileData.maximum; property bool original: "
                   "tileData.useRaw }");
        file.close();
        library->scan();
        QVERIFY(library->names().contains(name));
        board->edit(true);
        QVariantMap widget{{"kind", "qml"},
                           {"widget", "../TestPoint.qml"},
                           {"key", board->points().first().toMap()["key"]},
                           {"minimum", -12.5},
                           {"maximum", 3000.5},
                           {"raw", true}};
        QVERIFY(!board->put(-1, widget));
        widget["widget"] = name;
        widget["maximum"] = -12.5;
        QVERIFY(!board->put(-1, widget));
        widget["maximum"] = 3000.5;
        QVERIFY(board->put(-1, widget));
        QVERIFY(board->save("我的组件"));
        const auto scene = surface->quickWindow()->contentItem();
        QTRY_VERIFY(item(scene, "widgetHost"));
        auto host = item(scene, "widgetHost");
        QCOMPARE(host->property("problem").toString(), "untrusted");
        QVERIFY(!host->property("loaded").toBool());
        QTimer::singleShot(50, &window, [] {
            if (auto prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                prompt->button(QMessageBox::Yes)->click();
        });
        QVERIFY(library->trust(name));
        library->scan();
        QTRY_VERIFY(host->property("loaded").toBool());
        auto content = item(host, "widgetContent");
        QVERIFY(content && content->childItems().size() == 1);
        auto component = content->childItems().first();
        QCOMPARE(component->property("high").toDouble(), 3000.5);
        QVERIFY(component->property("original").toBool());
        QVERIFY(file.open(QIODevice::Append));
        file.write("\n// content changed");
        file.close();
        library->scan();
        QCOMPARE(host->property("problem").toString(), "untrusted");
        QVERIFY(content->childItems().isEmpty());
        window.action("toggle");

        // A previously unsaved layout gets its own copy, and local edits survive save and save-as.
        auto projects = window.findChild<Projects *>();
        const auto original = dir.filePath("Original/Original.psproj");
        const auto copy = dir.filePath("Copy/Copy.psproj");
        QVERIFY2(projects->saveFile(original), qPrintable(projects->error()));
        QFile componentFile(dir.filePath("Original/HMI/widgets/" + name));
        QVERIFY(componentFile.open(QIODevice::Append));
        QVERIFY(componentFile.write("\n// local edit") > 0);
        componentFile.close();
        QVERIFY(projects->saveFile(original));
        QVERIFY2(projects->saveFile(copy), qPrintable(projects->error()));
        QFile copied(dir.filePath("Copy/HMI/widgets/" + name));
        QVERIFY(copied.open(QIODevice::ReadOnly));
        QVERIFY(copied.readAll().endsWith("// local edit"));
    }
    void bundledDemo() {
        QTemporaryDir dir;
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        const QDir example(QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../examples/WidgetsDemo"));
        const QDir copy(dir.filePath("WidgetsDemo"));
        QVERIFY(QDir().mkpath(copy.path()));
        for (const auto name : {"WidgetsDemo.psproj", "layout.json"})
            QVERIFY(QFile::copy(example.filePath(name), copy.filePath(name)));
        QVERIFY(copyProjectAssets(example, copy));
        QVERIFY(w.openProject(copy.filePath("WidgetsDemo.psproj")));
        QVERIFY(!w.running());
        QCOMPARE(w.pageIndex(), 1);
        auto board = w.findChild<Board *>();
        auto surface = w.findChild<QQuickWidget *>("workbench");
        QVERIFY(board && surface);
        QCOMPARE(board->tiles().size(), 6);
        w.action("toggle");
        auto scene = surface->quickWindow()->contentItem();
        for (int i = 0; i < 4; ++i) {
            const auto spec = board->tiles()[i].toMap();
            QTRY_VERIFY(board->values()[spec.value("key").toString()].toMap().value("fresh").toBool());
            auto host = item(item(scene, "dashboardTile" + QString::number(i)), "widgetHost");
            QVERIFY(host);
            QVERIFY2(host->property("loaded").toBool(), qPrintable(host->property("problem").toString()));
        }
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(1850);
            QVERIFY(w.grab().save("widgets-demo.png"));
        }
        w.action("toggle");
    }
    void dashboard();
};

void WidgetsTests::dashboard() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto file = dir.filePath("组件布局/组件布局.psproj");
    QString error;
    QJsonObject layout;
    int id;
    {
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        w.action("demo");
        id = w.deviceId();
        QVERIFY(id > 0 && w.running());
        w.action("createBoard");
        QCOMPARE(w.pageIndex(), 1);
        auto surface = w.findChild<QQuickWidget *>("workbench");
        auto board = w.findChild<Board *>();
        auto widgets = w.findChild<Widgets *>();
        auto projects = w.findChild<Projects *>();
        QVERIFY(surface && board && widgets && projects);
        const auto scene = surface->quickWindow()->contentItem();
        auto add = w.findChild<QAction *>("boardAdd");
        QVERIFY(add);
        const auto before = board->projectData();
        w.go(0);
        add->trigger();
        QCOMPARE(w.pageIndex(), 1);
        QTRY_VERIFY(item(scene, "tilePreview") && item(scene, "previewCard"));
        QTRY_VERIFY(item(scene, "tileLibrary") && item(scene, "tileLibrary")->width() > 0);
        QVERIFY(item(scene, "tilePoint") && item(scene, "tileMinimum") && item(scene, "tileMaximum"));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(160);
            QVERIFY(w.grab().save("widget-settings.png"));
        }
        QVERIFY(click(surface, "tileKind_timer"));
        QTRY_VERIFY(item(scene, "tileSeconds") && item(scene, "hmiStart-1"));
        QVERIFY(!item(scene, "hmiStart-1")->isEnabled());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(160);
            QVERIFY(w.grab().save("timer-settings.png"));
        }
        QVERIFY(click(surface, "tileKind_button"));
        QTRY_VERIFY(item(scene, "hmiPress-1"));
        QVERIFY(!item(scene, "hmiPress-1")->isEnabled());
        QVERIFY(click(surface, "tileCancel"));
        QCOMPARE(board->projectData(), before);
        QTRY_VERIFY(!board->editing() && !item(scene, "tileCancel"));

        const int originalCount = board->tiles().size();
        add->trigger();
        QTRY_VERIFY(item(scene, "tileKind_timer"));
        QVERIFY(click(surface, "tileKind_timer"));
        QTRY_VERIFY(item(scene, "tileSeconds"));
        item(scene, "tileSeconds")->setProperty("text", "35");
        QVERIFY(click(surface, "tileApply"));
        QTRY_VERIFY(!board->editing() && !item(scene, "tileApply"));
        QCOMPARE(board->tiles().size(), originalCount + 1);
        const auto timer = board->tiles().last().toMap();
        QCOMPARE(timer.value("kind").toString(), QString("timer"));
        QCOMPARE(timer.value("seconds").toInt(), 35);
        QVERIFY(!timer.value("writeOnFinish").toBool());
        QVERIFY(timer.value("key").toString().isEmpty());

        board->edit(false);
        QVERIFY(board->editing());
        for (int i = int(board->tiles().size()) - 1; i >= 0; --i)
            board->remove(i);
        const auto points = board->points();
        QCOMPARE(points.size(), 4);
        const QStringList names{"数字读数.qml", "圆弧仪表.qml", "液位柱.qml", "状态灯.qml"};
        const QList<int> limits{100, 3000, 500, 1};
        for (int i = 0; i < names.size(); ++i) {
            QVERIFY2(widgets->names().contains(names.at(i)), qPrintable(names.at(i)));
            QVariantMap tile{
                {"kind", "qml"},  {"widget", names.at(i)},   {"key", points.at(i).toMap().value("key")},
                {"minimum", 0},   {"maximum", limits.at(i)}, {"span", 1},
                {"color", "blue"}};
            QVERIFY2(board->put(-1, tile), qPrintable(board->error()));
        }
        QVERIFY2(board->save("驱动状态"), qPrintable(board->error()));
        verifyWidgets(w, true);
        auto edit = w.findChild<QAction *>("boardEdit");
        QVERIFY(edit);
        edit->trigger();
        QVERIFY(!item(scene, "tileCancel"));
        QTRY_VERIFY(board->editing() && item(scene, "boardDrag0") && item(scene, "dashboardTile1"));
        // Wait for the edit toolbar to finish resizing the grid before mapping pointer coordinates.
        QTRY_VERIFY(item(scene, "boardDrag0")->width() > 0);
        QTRY_VERIFY(center(item(scene, "boardDrag0")).x() > center(item(scene, "dashboardTile0")).x());
        QTRY_VERIFY(item(scene, "boardDrag0")->height() > 0);
        QVERIFY(!surface->grabFramebuffer().isNull());
        auto title = item(scene, "boardName");
        QVERIFY(title);
        title->setProperty("text", "驱动状态 · 排序");
        checkReorder(surface, board, true);
        checkReorder(surface, board, false);
        QTRY_COMPARE(board->tiles().at(0).toMap().value("widget").toString(), names.at(1));
        QCOMPARE(board->tiles().at(1).toMap().value("widget").toString(), names.at(0));
        QTRY_VERIFY(item(scene, "boardResize0") && item(scene, "boardResize1"));
        const qreal previous = item(scene, "dashboardTile0")->width();
        resizeTile(surface, center(item(scene, "boardResize0")), center(item(scene, "boardResize1")));
        QTRY_COMPARE(board->tiles().at(0).toMap().value("span").toInt(), 2);
        QTRY_VERIFY(item(scene, "dashboardTile0") && item(scene, "dashboardTile0")->width() > previous);
        checkWideDrop(surface, board);
        QCOMPARE(title->property("text").toString(), "驱动状态 · 排序");
        for (int i = 1; i < 4; ++i)
            board->resize(i, 2);
        QVERIFY(click(surface, "boardSave"));
        QTRY_VERIFY(!board->editing());
        layout = board->projectData();
        verifyWidgets(w, true);
        const auto content = item(scene, "widgetContent");
        QVERIFY(content && content->childItems().size() == 1);
        QPointer<QQuickItem> previousInstance(content->childItems().first());
        w.go(0);
        QTRY_VERIFY(!item(scene, "widgetHost"));
        QTRY_VERIFY(previousInstance.isNull());
        w.go(1);
        verifyWidgets(w, true);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(250);
            QVERIFY(w.grab().save("widgets.png"));
        }
        w.action("toggle");
        QVERIFY(!w.running());
        QVERIFY2(projects->saveFile(file), qPrintable(projects->error()));
        for (const auto &name : names)
            QVERIFY(QFileInfo::exists(dir.filePath("组件布局/HMI/widgets/" + name)));
        // Adding from the unified picker to an existing project must copy the file only on commit.
        QVERIFY(QDir(dir.path()).mkpath("widgets"));
        const auto extra = dir.filePath("widgets/Custom.qml");
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath() + "/widgets/数字读数.qml", extra));
        const auto destination = dir.filePath("组件布局/HMI/widgets/Custom.qml");
        add->trigger();
        QTRY_VERIFY(item(scene, "tileKind_Custom.qml"));
        QVERIFY(click(surface, "tileKind_Custom.qml"));
        QVERIFY(click(surface, "tileCancel"));
        QTRY_VERIFY(!item(scene, "tileApply"));
        QVERIFY(!QFileInfo::exists(destination));
        add->trigger();
        QTRY_VERIFY(item(scene, "tileKind_Custom.qml"));
        QVERIFY(click(surface, "tileKind_Custom.qml"));
        QVERIFY(click(surface, "tileApply"));
        QTRY_VERIFY(!item(scene, "tileApply"));
        QVERIFY(QFileInfo::exists(destination));
        QCOMPARE(board->tiles().size(), 5);
        board->edit(false);
        board->remove(4);
        QVERIFY(board->save(board->title()));
        QVERIFY(projects->saveFile(file));
        QCOMPARE(readState(file).dashboard, layout);
        QVERIFY(w.close());
    }
    {
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.show();
        QCOMPARE(w.deviceId(), id);
        QVERIFY(!w.running());
        auto board = w.findChild<Board *>();
        QVERIFY(board);
        QCOMPARE(board->projectData(), layout);
        w.go(1);
        verifyWidgets(w, false);
    }
    // Open the project folder in an empty data directory, independent of local SQLite.
    QTemporaryDir clean;
    QVERIFY(clean.isValid());
    Window imported(clean.path());
    QVERIFY2(imported.initialize(error), qPrintable(error));
    imported.show();
    QVERIFY(imported.openProject(file));
    auto board = imported.findChild<Board *>();
    QVERIFY(board);
    QCOMPARE(board->projectData(), layout);
    imported.go(1);
    imported.action("toggle");
    verifyWidgets(imported, true);
}

QTEST_MAIN(WidgetsTests)
#include "widgets_tests.moc"
