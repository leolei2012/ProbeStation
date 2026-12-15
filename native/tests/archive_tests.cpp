#include "archive.h"
#include "config.h"
#include "sheets.h"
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
            QStringList headers{"北京时间"}, row{"2026-12-14 00:00:00.010"};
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
            QCOMPARE(clipboard->text(), "北京时间\t实际频率 · 1 (Hz)\t实际频率 · 2 (rpm)\r\n" +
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
                 QDateTime(QDate(2026, 1, 2), QTime(0, 0, 0, 123), QTimeZone::UTC).toMSecsSinceEpoch());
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
        archive->compareWith(2);
        QTRY_COMPARE(archive->comparisonCurveCount(), 2);
        QCOMPARE(archive->secondaryFields().size(), 4);
        archive->selectSignal(true, 1);
        QTRY_VERIFY(archive->comparisonStatus().contains("单位不同"));
        QCOMPARE(archive->comparisonCurveCount(), 0);
        archive->compareWith(0);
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
