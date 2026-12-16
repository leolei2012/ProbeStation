#include "archive.h"
#include "config.h"
#include "sheets.h"
#include "plot.h"
#include <cmath>
#include <QClipboard>
#include <QDockWidget>
#include <QAction>
#include <QMimeData>
#include <QStandardItemModel>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include "window.h"
#include <QtTest>

using namespace ps;

class ArchiveTests : public QObject {
    Q_OBJECT
  private slots:
    void historyDockState() {
        QTemporaryDir dir;
        int first = 0;
        QString error;
        {
            Window w(dir.path());
            QVERIFY2(w.initialize(error), qPrintable(error));
            w.show();
            w.action("demo");
            first = w.deviceId();
            auto toggle = w.findChild<QAction *>("toggleHistoryPlot");
            auto dock = w.findChild<QDockWidget *>("historyCurveDock");
            auto surface = w.findChild<QQuickWidget *>("workbench");
            QVERIFY(toggle && dock && surface);
            QVERIFY(!toggle->isVisible() && !dock->isVisible());
            w.go(2);
            QTRY_VERIFY(toggle->isVisible() && toggle->isChecked() && dock->isVisible());
            QTRY_VERIFY(surface->height() > dock->height());
            toggle->trigger();
            QTRY_VERIFY(!dock->isVisible());
            w.go(0);
            QVERIFY(!toggle->isVisible());
            w.go(2);
            QVERIFY(!dock->isVisible() && !toggle->isChecked());
            w.action("demo");
            const auto second = w.deviceId();
            QVERIFY(second != first);
            w.go(2);
            QTRY_VERIFY(toggle->isChecked() && dock->isVisible());
            QVERIFY(w.navigate(first, 2));
            QTRY_VERIFY(!toggle->isChecked() && !dock->isVisible());
            QVERIFY(w.navigate(second, 2));
            QTRY_VERIFY(toggle->isChecked() && dock->isVisible());
            QVERIFY(w.close());
        }
        Window reopened(dir.path());
        QVERIFY2(reopened.initialize(error), qPrintable(error));
        reopened.show();
        QVERIFY(reopened.navigate(first, 2));
        auto toggle = reopened.findChild<QAction *>("toggleHistoryPlot");
        QVERIFY(toggle && toggle->isVisible() && !toggle->isChecked());
        QVERIFY(reopened.close());
    }
    void spreadsheetCells() {
        QVERIFY(spreadsheetNumber("-12.5"));
        QVERIFY(spreadsheetNumber("1.23456789012345e-22"));
        QVERIFY(!spreadsheetNumber("0x0FAA"));
        QVERIFY(!spreadsheetNumber("0b0000000000000001"));
        QVERIFY(!spreadsheetNumber("18446744073709551615"));
        QVERIFY(!spreadsheetNumber("NaN"));
        QVERIFY(!spreadsheetNumber("=2+2"));
        if (QGuiApplication::platformName() != "offscreen")
            return;
        QStandardItemModel model(1, 3);
        model.setHorizontalHeaderLabels({"=2+2", "a\tb", "<X>"});
        model.setVerticalHeaderLabels({"2026-12-14 00:00:00.010"});
        model.setData(model.index(0, 0), "-10");
        model.setData(model.index(0, 1), "0x0FAA");
        model.setData(model.index(0, 2), "18446744073709551615");
        SampleSelection sheet(&model);
        sheet.selectAll();
        sheet.copy(true);
        auto data = QGuiApplication::clipboard()->mimeData();
        QVERIFY(data->text().contains("\t'=2+2\ta b\t<X>\r\n"));
        QVERIFY(data->text().endsWith("\t-10\t0x0FAA\t18446744073709551615"));
        QVERIFY(data->html().contains("&lt;X&gt;"));
        QVERIFY(!data->html().contains("x:num='18446744073709551615'"));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            sampleBook(sheet.cells(true), "excel-raw.xlsx");
            QStringList headers{"本地时间"}, row{"2026-12-14 00:00:00.010"};
            for (int i = 1; i <= 16384; ++i) {
                headers << "P" + QString::number(i);
                row << QString::number(i);
            }
            sampleBook({headers, row}, "curves-wide.xlsx");
        }
    }

    void sampleGrid() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto device = Device::example();
        auto &g = device.groups.first();
        g.points[1].name = g.points[0].name;
        while (g.count < 32) {
            Point p;
            p.address = g.start + g.count++;
            p.name = "寄存器 " + QString::number(g.count);
            g.points.append(p);
        }
        QString error;
        const qint64 base = 1700000000000LL;
        {
            Config config;
            QVERIFY(config.open(dir.filePath("profiles.sqlite"), error));
            QVERIFY(config.save(device, error));
            History store;
            store.open(dir.filePath("history.duckdb"));
            Batch samples;
            for (int n = 0; n <= 1000; ++n) {
                for (int i = 0; i < g.points.size(); ++i) {
                    if ((n == 999 && i == 1) || (n == 500 && i == 0))
                        continue;
                    auto reading = decode(device, g, g.points[i],
                                          {quint16(i == 0   ? 123
                                                   : i == 3 ? 1
                                                            : i)},
                                          base + n);
                    if (n == 1000 && !i)
                        reading.alarm = "超温";
                    samples << reading;
                }
            }
            samples << decode(device, g, g.points[2], {77}, base + 998);
            samples << decode(device, g, g.points[3], {1}, base + 2000);
            store.append(samples);
        }
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto archive = w.findChild<Archive *>();
        QVERIFY(archive);
        w.resize(820, 740);
        w.show();
        archive->editRange(clockText(base, true), clockText(base + 1001, true));
        w.go(2);
        QTRY_COMPARE_WITH_TIMEOUT(archive->fields().size(), 32, 8000);
        auto model = archive->rows();
        QCOMPARE(model->columnCount(), 0);
        QVERIFY(archive->selectedFields().isEmpty());
        archive->setSelectedFields({0});
        QTRY_VERIFY(archive->hasData());
        QCOMPARE(model->columnCount(), 1);
        // A time with only unselected samples does not take up a slot in the preview.
        QCOMPARE(model->headerData(999, Qt::Vertical).toString(), clockText(base, true));
        archive->setSelectedFields({0, 1, 2, 3});
        QTRY_COMPARE(model->columnCount(), 4);
        QCOMPARE(model->rowCount(), 1001); // 1,000 different milliseconds plus a repeated reading.
        QCOMPARE(model->headerData(0, Qt::Vertical).toString(), clockText(base + 1000, true));
        QCOMPARE(model->headerData(1000, Qt::Vertical).toString(), clockText(base + 1, true));
        QCOMPARE(model->headerData(2, Qt::Vertical), model->headerData(3, Qt::Vertical));
        QCOMPARE(model->headerData(0, Qt::Horizontal).toString(), "实际频率 · 1 (Hz)");
        QCOMPARE(model->headerData(1, Qt::Horizontal).toString(), "实际频率 · 2 (rpm)");
        QCOMPARE(model->index(0, 0).data().toString(), "12.3");
        QVERIFY(model->index(0, 0).data(Qt::UserRole).toBool());
        QVERIFY(model->index(0, 0).data(Qt::ToolTipRole).toString().contains("超温"));
        QCOMPARE(model->index(0, 3).data().toString(), "1");
        QVERIFY(model->index(0, 3).data(Qt::ToolTipRole).toString().contains("运行"));
        QCOMPARE(model->index(1, 1).data().toString(), "—");
        QCOMPARE(model->index(2, 2).data().toString(), "7.7");
        QCOMPARE(model->index(3, 2).data().toString(), "0.2");
        QCOMPARE(model->index(1000, 3).data().toString(), "1");
        auto surface = w.findChild<QQuickWidget *>("workbench");
        auto root = surface->rootObject();
        auto item = [&](const QString &name) -> QQuickItem * {
            QList<QQuickItem *> pending{surface->quickWindow()->contentItem()};
            while (!pending.isEmpty()) {
                auto current = pending.takeLast();
                if (current->objectName() == name)
                    return current;
                pending.append(current->childItems());
            }
            return nullptr;
        };
        auto table = item("historyTable");
        auto header = item("historyPointHeader");
        auto times = item("historyTimeHeader");
        QVERIFY(table && header && times);
        auto query = item("historyQuery");
        QVERIFY(query);
        QVERIFY(query->mapToScene({query->width(), 0}).x() <= root->width());
        QTRY_VERIFY(table->property("contentWidth").toReal() > table->width());
        auto sheet = archive->sheet();
        auto at = [](QQuickItem *item, int x, int y) { return item->mapToScene(QPointF(x, y)).toPoint(); };
        QTest::qWait(100);
        const auto first = at(table, 60, 16);
        QTest::mouseClick(surface, Qt::LeftButton, {}, first);
        QTRY_COMPARE(sheet->block(), QRect(0, 0, 1, 1));
        QTest::keyClick(surface, Qt::Key_Down, Qt::ShiftModifier);
        QTRY_COMPARE(sheet->block(), QRect(0, 0, 1, 2));
        QTest::keyClick(surface, Qt::Key_Right);
        QTRY_COMPARE_WITH_TIMEOUT(sheet->block(), QRect(1, 1, 1, 1), 600);
        QTest::keyClick(surface, Qt::Key_Escape);
        QTRY_VERIFY(!sheet->hasSelection());
        QTest::mousePress(surface, Qt::LeftButton, {}, first);
        QTest::mouseMove(surface, at(table, 90, 16), 20);
        QTest::mouseMove(surface, at(table, 200, 48), 20);
        QTest::mouseRelease(surface, Qt::LeftButton, {}, at(table, 200, 48));
        QTRY_COMPARE(sheet->block(), QRect(0, 0, 2, 2));
        QVERIFY(sheet->summary().contains("数值 3 个"));
        QVERIFY(sheet->summary().contains("求和 25.6"));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(150);
            QVERIFY(w.grab().save("grid-selection.png"));
            sampleBook(sheet->cells(true, true), "excel-check.xlsx");
        }
        if (QGuiApplication::platformName() == "offscreen") {
            QTest::keyClick(surface, Qt::Key_C, Qt::ControlModifier);
            auto clipboard = QGuiApplication::clipboard();
            QCOMPARE(clipboard->text(), "12.3\t1\r\n12.3\t");
            QVERIFY(clipboard->mimeData()->html().contains("x:num='12.3'"));
            QTest::keyClick(surface, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
            QCOMPARE(clipboard->text(), "本地时间\t实际频率 · 1 (Hz)\t实际频率 · 2 (rpm)\r\n" +
                                            clockText(base + 1000, true) + "\t12.3\t1\r\n" +
                                            clockText(base + 999, true) + "\t12.3\t");
        }
        const auto path = dir.filePath("采样明细.xlsx");
        sampleBook(sheet->cells(true), path);
        QVERIFY(QFileInfo(path).size() > 0);
        QTest::mouseClick(surface, Qt::RightButton, {}, first);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(200);
            QVERIFY(w.grab().save("grid-menu.png"));
        }
        auto card = item("sampleTable");
        QVERIFY(card);
        auto menu = card->findChild<QObject *>("sampleCellMenu");
        QVERIFY(menu);
        QTRY_VERIFY_WITH_TIMEOUT(menu->property("visible").toBool(), 800);
        QCOMPARE(sheet->block(), QRect(0, 0, 2, 2));
        QTest::keyClick(surface, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!menu->property("visible").toBool(), 800);
        QTest::keyClick(surface, Qt::Key_A, Qt::ControlModifier);
        QTRY_COMPARE(sheet->block(), QRect(0, 0, 4, 1001));
        QTest::mouseClick(surface, Qt::LeftButton, {}, at(header, 200, 16));
        QTRY_COMPARE(sheet->block(), QRect(1, 0, 1, 1001));
        QTest::mouseClick(surface, Qt::LeftButton, {}, at(times, 60, 48));
        QTRY_COMPARE(sheet->block(), QRect(0, 1, 4, 1));
        const auto edge = at(header, 141, 16);
        const auto previous = table->property("contentWidth").toReal();
        QTest::mousePress(surface, Qt::LeftButton, {}, edge);
        QTest::mouseMove(surface, edge + QPoint(50, 0), 30);
        QTest::mouseRelease(surface, Qt::LeftButton, {}, edge + QPoint(50, 0));
        QTRY_VERIFY_WITH_TIMEOUT(table->property("contentWidth").toReal() > previous, 1000);
        QTest::mouseDClick(surface, Qt::LeftButton, {}, edge + QPoint(50, 0));
        QTRY_VERIFY_WITH_TIMEOUT(table->property("contentWidth").toReal() <= previous, 1000);
        const int fitted = archive->columnWidth(0);
        QCOMPARE(fitted, sheet->fittedWidth(0));
        table->setProperty("contentX", 90);
        table->setProperty("contentY", 256);
        QTRY_COMPARE(header->property("contentX").toReal(), 90.);
        QTRY_COMPARE(times->property("contentY").toReal(), 256.);
        QCOMPARE(times->x(), 0.);
        QCOMPARE(header->y(), 0.);
        archive->setRaw(true);
        QCOMPARE(model->headerData(0, Qt::Horizontal).toString(), "实际频率 · 1");
        QCOMPARE(model->index(0, 0).data().toString(), "123");
        QCOMPARE(model->index(1, 1).data().toString(), "—");
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(150);
            QVERIFY(w.grab().save("grid-wide.png"));
        }
        archive->setSelectedFields({0, 15, 3});
        archive->setSelectedFields({0, 3, 15});
        QTRY_COMPARE(model->columnCount(), 3);
        QVERIFY(sheet->block().isEmpty());
        QTRY_COMPARE(item("exportSamples")->property("text").toString(), "导出表格…");
        QVERIFY(!sheet->hasSelection());
        QCOMPARE(model->headerData(1, Qt::Horizontal).toString(), "运行状态");
        QCOMPARE(model->index(0, 2).data().toString(), "15");
        QCOMPARE(archive->columnWidth(0), fitted);
        archive->setSelectedFields({3, 0});
        QTRY_COMPARE(model->columnCount(), 2);
        QCOMPARE(archive->columnWidth(0), -1);
        QCOMPARE(archive->columnWidth(1), fitted);
        archive->resetColumnWidths();
        QCOMPARE(archive->columnWidth(1), -1);
        archive->setSelectedFields({0});
        QTRY_COMPARE(model->columnCount(), 1);
        QCOMPARE(model->rowCount(), 1000);
        QCOMPARE(archive->historyCurveCount(), 1);
        w.resize(1440, 860);
        table->setProperty("contentY", 0);
        QTRY_VERIFY(table->width() >= 144 && table->width() < 250);
        QTRY_COMPARE(header->width(), table->width());
        QTRY_VERIFY(item("sampleDetails") && item("sampleDetails")->isVisible());
        QVERIFY(!item("sampleDetails")->property("selected").toBool());
        auto detailTime = item("sampleDetailTime");
        QVERIFY(detailTime);
        QTRY_COMPARE(detailTime->property("text").toString(), clockText(base + 1000, true));
        QCOMPARE(archive->currentSample().value("raw").toString(), "123");
        QCOMPARE(archive->currentSample().value("physical").toString(), "12.3 Hz");
        QCOMPARE(archive->currentSample().value("alarm").toString(), "超温");
        QTest::qWait(100);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(w.grab().save("compact-latest.png"));
        QTest::mouseClick(surface, Qt::LeftButton, {}, at(table, 42, 48));
        QTRY_COMPARE(sheet->block(), QRect(0, 1, 1, 1));
        QVERIFY(item("sampleDetails")->property("selected").toBool());
        QCOMPARE(item("exportSamples")->property("text").toString(), "导出选区…");
        QTRY_COMPARE(detailTime->property("text").toString(), clockText(base + 999, true));
        QVERIFY(archive->currentSample().value("alarm").toString().isEmpty());
        QCOMPARE(sheet->cells(true).first().size(), 2);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(100);
            QVERIFY(w.grab().save("compact-selected.png"));
        }
        QTest::keyClick(surface, Qt::Key_Escape);
        QTRY_COMPARE(detailTime->property("text").toString(), clockText(base + 1000, true));
        archive->setRaw(false);
        QTRY_VERIFY(archive->hasData() && !archive->querying());
        QCOMPARE(sheet->cells(true, true).at(1).at(1), "12.3");
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            w.resize(820, 740);
            QTest::qWait(150);
            QVERIFY(w.grab().save("compact-small.png"));
            w.resize(1440, 860);
            QTest::qWait(150);
            QVERIFY(w.grab().save("compact-physical.png"));
        }
        const auto autoWidth = table->width();
        const auto singleEdge = at(header, qRound(autoWidth) - 3, 14);
        QTest::mousePress(surface, Qt::LeftButton, {}, singleEdge);
        QTest::mouseMove(surface, singleEdge + QPoint(80, 0), 30);
        QTest::mouseRelease(surface, Qt::LeftButton, {}, singleEdge + QPoint(80, 0));
        QTRY_COMPARE(table->width(), autoWidth + 80);
        QTRY_COMPARE(header->width(), table->width());
        w.resize(820, 740);
        QTRY_VERIFY(!item("sampleDetails")->isVisible());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(100);
            QVERIFY(w.grab().save("compact-narrow.png"));
        }

        auto click = [&](const QString &name) {
            auto button = item(name);
            if (!button || !button->isEnabled() || !button->isVisible())
                return false;
            QTest::mouseClick(surface, Qt::LeftButton, {},
                              button->mapToScene(button->boundingRect().center()).toPoint());
            return true;
        };
        QVERIFY(click("overlay"));
        QTRY_VERIFY(item("overlayPoint4"));
        auto panel = item("overlayPanel");
        auto search = item("overlaySearch");
        auto list = item("overlayList");
        QVERIFY(panel && search && list);
        QTRY_VERIFY(panel->width() > 500 && panel->width() < surface->width());
        QTRY_COMPARE(list->property("count").toInt(), 32);
        QVERIFY(item("overlayPoint0")->isEnabled());
        QVERIFY(click("overlayPoint0"));
        QCOMPARE(archive->historyCurveCount(), 0);
        QCOMPARE(model->columnCount(), 0);
        QCOMPARE(model->rowCount(), 0);
        QVERIFY(!archive->querying());
        QVERIFY(!item("overlayClear")->isEnabled());
        w.resize(1440, 900);
        QTRY_VERIFY(panel->width() >= 900 && panel->height() > 410);
        QTRY_VERIFY(list->property("cellWidth").toReal() * 2 <= list->width());
        QTRY_VERIFY(item("overlayPoint3") && item("overlayInfo"));
        QTest::mouseMove(surface, at(item("overlayPoint3"), 36, 16));
        QTRY_VERIFY(item("overlayInfo")->property("text").toString().contains("运行状态"));
        QVERIFY(item("overlayInfo")->property("text").toString().contains(clockText(base + 1000, true)));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(180);
            QVERIFY(w.grab().save("picker-large.png"));
        }
        // A filtered row must still target its original field, even across a resize.
        search->setProperty("text", " 0X301F ");
        QTRY_COMPARE(list->property("count").toInt(), 1);
        QTRY_VERIFY(item("overlayPoint31"));
        QVERIFY(click("overlayPoint31"));
        QTRY_COMPARE(archive->historyCurveCount(), 1);
        QCOMPARE(archive->selectedFields(), QVariantList{31});
        search->setProperty("text", "实际频率");
        QTRY_COMPARE(list->property("count").toInt(), 2);
        QVERIFY(click("overlaySelectAll"));
        QTRY_COMPARE(archive->historyCurveCount(), 3);
        QCOMPARE(archive->selectedFields(), (QVariantList{31, 0, 1}));
        QVERIFY(!item("overlaySelectAll")->isEnabled());
        QVERIFY(click("overlayClear"));
        QTRY_COMPARE(archive->historyCurveCount(), 1);
        QCOMPARE(archive->selectedFields(), QVariantList{31});
        search->setProperty("text", "no such point");
        QTRY_COMPARE(list->property("count").toInt(), 0);
        QVERIFY(!item("overlaySelectAll")->isEnabled());
        QVERIFY(!item("overlayClear")->isEnabled());
        QVERIFY(click("overlayDone"));
        w.resize(820, 740);
        QTRY_VERIFY(surface->width() < 820);
        QVERIFY(click("overlay"));
        QTRY_COMPARE(list->property("count").toInt(), 32);
        QTRY_VERIFY(list->property("cellWidth").toReal() > list->width() / 2);
        QVERIFY(click("overlayClear"));
        QCOMPARE(archive->historyCurveCount(), 0);
        QTRY_VERIFY(item("overlayPoint4"));
        for (int i = 0; i <= 4; ++i) {
            const auto key = "overlayPoint" + QString::number(i);
            QVERIFY(click(key));
            QTRY_COMPARE(archive->historyCurveCount(), i + 1);
            QCOMPARE(model->columnCount(), i + 1);
        }
        QVERIFY(click("overlaySelectAll"));
        QTRY_COMPARE(archive->historyCurveCount(), 32);
        QCOMPARE(model->columnCount(), 32);
        QVERIFY(archive->currentSample().isEmpty());
        QTRY_VERIFY(!item("sampleDetails")->isVisible());
        QTRY_VERIFY(table->width() > 300);
        QCOMPARE(archive->selectedFields().size(), 32);
        QCOMPARE(model->index(0, 31).data().toString(), "31");
        QVERIFY(!item("overlaySelectAll")->isEnabled());
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(100);
            QVERIFY(w.grab().save("curves-picker.png"));
            sampleBook(sheet->cells(true, true), "curves-32.xlsx");
        }
        QVERIFY(click("overlayPoint2"));
        QTRY_COMPARE(archive->historyCurveCount(), 31);
        QCOMPARE(model->columnCount(), 31);
        QCOMPARE(model->index(0, 2).data().toString(), "1");
        QVERIFY(click("overlayDone"));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            w.resize(1320, 820);
            QTest::qWait(200);
            QVERIFY(w.grab().save("curves-history.png"));
        }

        // Only one point has samples here. Its original index is 3, now remapped to 0.
        archive->editRange(clockText(base + 2000, true), clockText(base + 2001, true));
        archive->query();
        QTRY_COMPARE(archive->historyCurveCount(), 1);
        QCOMPARE(archive->fields().size(), 1);
        QCOMPARE(archive->selectedFields(), QVariantList{0});
        QCOMPARE(model->headerData(0, Qt::Horizontal).toString(), "运行状态");
        // A short period does not discard temporarily unavailable points.
        archive->editRange(clockText(base, true), clockText(base + 1001, true));
        archive->query();
        QTRY_COMPARE(archive->historyCurveCount(), 31);
        QCOMPARE(archive->selectedFields().at(2).toInt(), 3);
        archive->editRange(clockText(base + 2000, true), clockText(base + 2001, true));
        archive->query();
        QTRY_COMPARE(archive->historyCurveCount(), 1);
        QVERIFY(click("overlay"));
        QTRY_VERIFY(item("overlayPoint0") && item("overlayPoint0")->isEnabled());
        QVERIFY(click("overlayPoint0"));
        QVERIFY(click("overlayDone"));
        QVERIFY(!archive->hasData());
        QVERIFY(item("historyEmpty")->isVisible());
        QVERIFY(item("historyEmpty")->property("text").toString().contains("选择点位"));
        archive->query();
        QTRY_COMPARE(archive->fields().size(), 1);
        QVERIFY(!archive->querying());
        QVERIFY(archive->selectedFields().isEmpty());
        QCOMPARE(archive->historyCurveCount(), 0);
        QCOMPARE(model->columnCount(), 0);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(130);
            QVERIFY(w.grab().save("empty-history.png"));
        }
        QVERIFY(click("overlay"));
        QTRY_VERIFY(item("overlayPoint0") && !item("overlayPoint0")->property("checked").toBool());
        QVERIFY(click("overlayPoint0"));
        QTRY_COMPARE(archive->historyCurveCount(), 1);
        QCOMPARE(model->columnCount(), 1);
        QVERIFY(click("overlayDone"));
        QVERIFY(w.close());
    }

    void localTimeExport() {
        QTemporaryDir dir;
        auto device = Device::example();
        device.id = 1;
        const auto &group = device.groups.first();
        History store;
        store.open(dir.filePath("history.duckdb"));
        Batch batch;
        for (const auto &date : {QDate(2025, 1, 18), QDate(2025, 7, 18), QDate(2025, 12, 18)}) {
            const QDateTime local(date, QTime(12, 0, 1, 123));
            batch << decode(device, group, group.points.first(), {12}, local.toMSecsSinceEpoch());
            QCOMPARE(clockText(batch.last().time, true), local.toString("yyyy-MM-dd HH:mm:ss.zzz"));
        }
        store.append(batch);
        QFile file(dir.filePath("local.csv"));
        store.exportCsv({1, batch.first().time, batch.last().time + 1}, file.fileName());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readLine().contains("local_time,device"));
        for (const auto &sample : batch) {
            const auto row = file.readLine().trimmed();
            QVERIFY2(row.startsWith(clockText(sample.time, true).toUtf8()), row.constData());
            QVERIFY(row.endsWith("," + QByteArray::number(sample.time)));
        }
    }

    void experimentComparison() {
        QTemporaryDir dir;
        QString error;
        auto device = Device::example();
        const auto &group = device.groups.first();
        const auto base = QDateTime(QDate(2025, 12, 9), QTime(9, 0)).toMSecsSinceEpoch();
        {
            Config config;
            QVERIFY(config.open(dir.filePath("profiles.sqlite"), error));
            QVERIFY(config.save(device, error));
            History store;
            store.open(dir.filePath("history.duckdb"));
            for (int i = 0; i < 3; ++i) {
                const auto start = base - i * 3600000LL;
                const auto length = 180 + 30 * i;
                Batch samples;
                for (int s = 0; s < length; ++s) {
                    const auto time = start + 1000 * s;
                    const double t = qMax(0, s - 12 - 4 * i);
                    const double speed = (45 + i * 3) * (1 - std::exp(-t / 22)) + 2 * std::sin(t / 12);
                    samples << decode(device, group, group.points[0], {quint16(10 * speed)}, time);
                    samples << decode(device, group, group.points[1],
                                      {quint16(speed * 28 + 40 * std::sin(t / 7))}, time);
                    if (i < 2)
                        samples << decode(device, group, group.points[2], {3120}, time);
                    else {
                        auto point = group.points[2];
                        point.unit = "mV";
                        samples << decode(device, group, point, {1000}, time);
                    }
                }
                store.append(samples);
                store.save({{}, QString("升速测试 · 第 %1 轮").arg(3 - i), "对比启动响应与稳定转速",
                            {device.id, start, start + 1000 * length}, true});
            }
        }
        Window w(dir.path());
        QVERIFY2(w.initialize(error), qPrintable(error));
        w.resize(1320, 946);
        w.show();
        auto archive = w.findChild<Archive *>();
        auto dock = w.findChild<QDockWidget *>("experimentCurveDock");
        auto toggle = w.findChild<QAction *>("toggleExperimentPlot");
        auto view = w.findChild<QQuickWidget *>("experimentCurveView");
        auto main = w.findChild<QQuickWidget *>("workbench");
        QVERIFY(archive && dock && toggle && view && main);
        auto item = [](QQuickWidget *widget, const QString &name) -> QQuickItem * {
            QList<QQuickItem *> items{widget->quickWindow()->contentItem()};
            while (!items.isEmpty()) {
                auto p = items.takeLast();
                if (p->objectName() == name)
                    return p;
                items.append(p->childItems());
            }
            return nullptr;
        };
        auto click = [&](QQuickWidget *widget, const QString &name) {
            auto p = item(widget, name);
            if (!p || !p->isVisible() || !p->isEnabled())
                return false;
            QTest::mouseClick(widget, Qt::LeftButton, {}, p->mapToScene(p->boundingRect().center()).toPoint());
            return true;
        };
        w.go(3);
        QTRY_COMPARE(archive->comparisonCurveCount(), 1);
        QTRY_VERIFY(dock->isVisible() && toggle->isChecked());
        QTRY_VERIFY(item(main, "compareRecord2"));
        QVERIFY(click(main, "compareRecord1"));
        QTRY_COMPARE(archive->comparedRecords(), (QVariantList{0, 1}));
        QVERIFY(click(main, "compareRecord2"));
        QTRY_COMPARE(archive->comparedRecords(), (QVariantList{0, 1, 2}));
        QTRY_COMPARE(archive->comparisonCurveCount(), 3);
        QCOMPARE(archive->comparisonPoints().size(), 4);
        QVERIFY(click(view, "pickExperimentPoints"));
        QTRY_VERIFY(item(view, "experimentPoint1"));
        QVERIFY(click(view, "experimentPoint1"));
        QVERIFY(click(view, "experimentDone"));
        QTRY_COMPARE(archive->comparisonCurveCount(), 6);
        QCOMPARE(archive->comparisonPlots().size(), 2);
        auto plot = [&](int i) {
            return qobject_cast<Plot *>(item(view, "comparisonPlot" + QString::number(i)));
        };
        QTRY_VERIFY(plot(0) && plot(1) && !plot(1)->plotArea().isEmpty());
        QCOMPARE(plot(0)->viewBounds().left(), 0.);
        QCOMPARE(plot(1)->viewBounds().right(), 240000.);
        QTest::qWait(100);
        auto center = plot(0)->mapToScene(plot(0)->plotArea().center()).toPoint();
        QTest::mouseMove(view, center, 15);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(plot(1)->linkedTime() - 120000.) < 500., 2000);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS"))
            QVERIFY(w.grab().save("experiment-hover.png"));
        QVERIFY(plot(0)->setTickSpacing(10000, 0));
        QVERIFY(plot(0)->viewBounds().width() < plot(1)->viewBounds().width());
        const auto earlier = center - QPoint(130, 0);
        const auto local = plot(0)->mapFromScene(earlier);
        QTest::mouseMove(view, earlier);
        QTRY_VERIFY(qAbs(plot(1)->linkedTime() - plot(0)->timeAt(local.x(), local.y())) < 1.);
        plot(0)->resetView();
        QTest::mouseMove(view, {5, 5});
        QTRY_VERIFY(!qIsFinite(plot(1)->linkedTime()));
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(160);
            QVERIFY(w.grab().save("experiment-many.png"));
        }
        archive->setTimeAlignment(1);
        QCOMPARE(plot(0)->viewBounds().left(), -240000.);
        QCOMPARE(plot(1)->viewBounds().right(), 0.);
        QVERIFY(plot(1)->setTickSpacing(5000, 0));
        QVERIFY(plot(1)->viewBounds().right() < 0.);
        plot(1)->resetView();
        archive->setOffset(1, 1234);
        QCOMPARE(plot(1)->viewBounds().right(), 1234.);
        archive->setTimeAlignment(2);
        QCOMPARE(plot(0)->viewBounds().left(), double(base - 7200000));
        QCOMPARE(plot(1)->viewBounds().right(), double(base + 180000));
        QVERIFY(!archive->setZeroAt(0, 0));
        archive->setTimeAlignment(0);
        QCOMPARE(archive->offsets().at(1).toLongLong(), 0LL);
        QVERIFY(archive->setZeroAt(1, 16000));
        QVERIFY(archive->setZeroAt(2, 20000));
        QVERIFY(!archive->setZeroAt(0, 181000));
        QCOMPARE(plot(0)->viewBounds().left(), -20000.);
        QCOMPARE(plot(1)->viewBounds().left(), -20000.);
        QVERIFY(click(view, "adjustExperiment"));
        QTRY_VERIFY(item(view, "pickZero")->isVisible());
        auto target = item(view, "shiftTarget");
        QVERIFY(target);
        QTRY_COMPARE(target->property("currentIndex").toInt(), 1);
        QVERIFY(target->property("displayText").toString().startsWith("2 · "));
        QVERIFY(click(view, "pickZero"));
        const auto pos = plot(0)->mapToScene(plot(0)->plotArea().center()).toPoint();
        QTest::mouseClick(view, Qt::LeftButton, {}, pos);
        QTRY_VERIFY(qAbs(archive->offsets().at(1).toLongLong() + 116000) < 500);
        QTest::mousePress(view, Qt::LeftButton, {}, pos);
        QTest::mouseMove(view, pos + QPoint(40, 0));
        QTest::mouseRelease(view, Qt::LeftButton, {}, pos + QPoint(40, 0));
        QTRY_VERIFY(archive->offsets().at(1).toLongLong() > -110000);
        archive->resetOffsets();
        archive->setOffset(1, -4000);
        archive->setOffset(2, -8000);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(150);
            QVERIFY(w.grab().save("experiment-adjust.png"));
            w.resize(815, 640);
            QTest::qWait(180);
            QVERIFY(w.grab().save("experiment-small.png"));
            w.resize(1320, 946);
        }
        QVERIFY(click(view, "adjustExperiment"));
        archive->setComparisonFields({0, 1, 2, 3, 2, -1});
        QTRY_COMPARE(archive->comparisonCurveCount(), 9);
        QCOMPARE(archive->comparisonPlots().size(), 4);
        QCOMPARE(archive->comparisonPlots().at(2).toMap()["count"].toInt(), 2);
        QCOMPARE(archive->comparisonPlots().at(3).toMap()["count"].toInt(), 1);
        archive->setComparisonFields({});
        QCOMPARE(archive->comparisonCurveCount(), 0);
        archive->setComparisonFields({0, 1});
        QTRY_COMPARE(archive->comparisonCurveCount(), 6);
        dock->setFloating(true);
        dock->resize(930, 630);
        QTRY_VERIFY(dock->isFloating() && dock->isVisible());
        QTRY_VERIFY(plot(1) && plot(1)->width() > 800);
        if (qEnvironmentVariableIsSet("PS_SCREENSHOTS")) {
            QTest::qWait(160);
            QVERIFY(dock->grab().save("experiment-window.png"));
        }
        dock->close();
        QTRY_VERIFY(!dock->isVisible() && !toggle->isChecked());
        toggle->trigger();
        QTRY_VERIFY(dock->isVisible());
        dock->setFloating(false);
        w.go(0);
        QTRY_VERIFY(!dock->isVisible());
        archive->resetDevice();
        w.go(3);
        QTRY_COMPARE(archive->comparisonCurveCount(), 6);
        QCOMPARE(archive->offsets().at(2).toLongLong(), -8000LL);
        QCOMPARE(archive->selectedComparisonFields(), (QVariantList{0, 1}));
        archive->toggleComparison(1);
        QTRY_COMPARE(archive->comparisonCurveCount(), 4);
        QCOMPARE(archive->offsets().at(1).toLongLong(), -8000LL);
        archive->clearComparisons();
        QTRY_COMPARE(archive->comparisonCurveCount(), 2);
        QVERIFY(w.close());
    }

    void historyAndExperiments() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Window w(dir.path());
        QString error;
        QVERIFY2(w.initialize(error), qPrintable(error));
        auto archive = w.findChild<Archive *>();
        QVERIFY(archive);
        w.show();
        w.action("demo");
        const auto device = w.deviceId();
        QVERIFY(device > 0);
        // End timestamps are exclusive. Let the first sample precede the query.
        QTest::qWait(30);
        w.go(2);
        QTRY_COMPARE(archive->fields().size(), 4);
        QVERIFY(archive->selectedFields().isEmpty());
        archive->setSelectedFields({0});
        QTRY_VERIFY(archive->hasData());
        QVERIFY(archive->rows()->rowCount() >= 1);
        QCOMPARE(archive->rows()->columnCount(), 1);
        QCOMPARE(archive->rows()->headerData(0, Qt::Horizontal).toString(), "实际频率 (Hz)");
        QVERIFY(archive->rows()->headerData(0, Qt::Vertical).toString().contains(":"));
        QCOMPARE(archive->fields().size(), 4);
        QTRY_COMPARE(archive->historyCurveCount(), 1);
        archive->setSelectedFields({0, 1, 2, 3});
        QTRY_COMPARE(archive->historyCurveCount(), 4);
        QCOMPARE(archive->rows()->columnCount(), 4);
        QCOMPARE(archive->selectedFields().size(), 4);
        archive->setRaw(true);
        archive->setSelectedFields({1, 2, 3});
        QTRY_COMPARE(archive->historyCurveCount(), 3);
        QCOMPARE(archive->rows()->columnCount(), 3);
        QCOMPARE(archive->rows()->headerData(0, Qt::Horizontal).toString(), "电机转速");
        QCOMPARE(archive->selectedFields().size(), 3);
        archive->editRange("2026-01-02 08:00:00.123", "2026-01-02 08:01:00.123");
        QCOMPARE(archive->range().from,
                 QDateTime(QDate(2026, 1, 2), QTime(8, 0, 0, 123)).toMSecsSinceEpoch());
        QCOMPARE(archive->range().to - archive->range().from, 60000);
        QVERIFY(!archive->hasData());
        archive->editRange("invalid", "2026-01-02 08:01:00.123");
        QVERIFY(!archive->validRange());
        archive->recent(60);
        QTRY_VERIFY(archive->hasData());
        archive->saveExperiment({}, "首轮", "已锁定", true);
        QTRY_COMPARE(w.pageIndex(), 3);
        QTRY_COMPARE(archive->records().size(), 1);
        QTRY_COMPARE(archive->comparisonCurveCount(), 1);
        w.go(2);
        archive->recent(15);
        QTRY_VERIFY(archive->hasData());
        // A cleared preview does not change the queried time range saved as an experiment.
        archive->setSelectedFields({});
        QVERIFY(!archive->hasData());
        archive->saveExperiment({}, "第二轮", "作为参考", false);
        QTRY_COMPARE(archive->records().size(), 2);
        archive->selectRecord(0);
        archive->toggleComparison(1);
        QTRY_COMPARE(archive->comparisonCurveCount(), 2);
        archive->setManualPair(true);
        QVERIFY(archive->manualPair());
        QCOMPARE(archive->secondaryFields().size(), 1);
        QVERIFY(archive->secondaryFields().first().contains("Hz"));
        archive->selectSignal(false, 1);
        QCOMPARE(archive->secondaryFields().size(), 1);
        QVERIFY(archive->secondaryFields().first().contains("rpm"));
        QTRY_COMPARE(archive->comparisonCurveCount(), 2);
        archive->clearComparisons();
        QTRY_COMPARE(archive->comparisonCurveCount(), 1);
        auto id = archive->records().at(0).toMap().value("uid").toString();
        QVERIFY(!id.isEmpty());
        archive->saveExperiment(id, "已更新", "修改备注", true);
        QTRY_COMPARE(archive->records().at(0).toMap().value("title").toString(), QString("已更新"));
        w.go(4);
        QTRY_VERIFY(!archive->stats().isEmpty());
        QVERIFY(archive->stats().value("protectedRows").toString() != "0");
        w.action("demo");
        QVERIFY(w.deviceId() != device);
        QVERIFY(archive->selectedFields().isEmpty());
        QVERIFY(!archive->hasData());
        QVERIFY(w.close());
    }
};
QTEST_MAIN(ArchiveTests)
#include "archive_tests.moc"
