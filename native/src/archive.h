#pragma once
#include "history.h"
#include "sampleselection.h"

namespace ps {
class Window;
class Plot;
class HistoryTable;

class Archive final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel *rows READ rows CONSTANT)
    Q_PROPERTY(SampleSelection *sheet READ sheet CONSTANT)
    Q_PROPERTY(QVariantMap currentSample READ currentSample NOTIFY currentSampleChanged)
    Q_PROPERTY(QString beginText READ beginText NOTIFY periodChanged)
    Q_PROPERTY(QString endText READ endText NOTIFY periodChanged)
    Q_PROPERTY(bool validRange READ validRange NOTIFY periodChanged)
    Q_PROPERTY(int preset READ preset NOTIFY periodChanged)
    Q_PROPERTY(QStringList fields READ fields NOTIFY fieldsChanged)
    Q_PROPERTY(QVariantList pointOptions READ pointOptions NOTIFY fieldsChanged)
    Q_PROPERTY(QVariantList selectedFields READ selectedFields NOTIFY previewChanged)
    Q_PROPERTY(bool raw READ raw NOTIFY previewChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY previewChanged)
    Q_PROPERTY(bool querying READ querying NOTIFY previewChanged)
    Q_PROPERTY(bool hasData READ hasData NOTIFY previewChanged)
    Q_PROPERTY(QVariantList records READ records NOTIFY recordsChanged)
    Q_PROPERTY(int selectedRecord READ selectedRecord NOTIFY comparisonSelectionChanged)
    Q_PROPERTY(QVariantList comparedRecords READ comparedRecords NOTIFY comparisonSelectionChanged)
    Q_PROPERTY(bool comparisonVisible READ comparisonVisible WRITE setComparisonVisible NOTIFY comparisonVisibleChanged)
    Q_PROPERTY(QVariantList comparisonPoints READ comparisonPoints NOTIFY comparisonFieldsChanged)
    Q_PROPERTY(QVariantList selectedComparisonFields READ selectedComparisonFields NOTIFY signalsChanged)
    Q_PROPERTY(QVariantList comparisonPlots READ comparisonPlots NOTIFY plotsChanged)
    Q_PROPERTY(int comparisonCurveCount READ comparisonCurveCount NOTIFY plotsChanged)
    Q_PROPERTY(bool manualPair READ manualPair NOTIFY signalsChanged)
    Q_PROPERTY(int timeAlignment READ timeAlignment WRITE setTimeAlignment NOTIFY alignmentChanged)
    Q_PROPERTY(QVariantList offsets READ offsets NOTIFY alignmentChanged)
    Q_PROPERTY(QStringList primaryFields READ primaryFields NOTIFY signalsChanged)
    Q_PROPERTY(QStringList secondaryFields READ secondaryFields NOTIFY signalsChanged)
    Q_PROPERTY(int primaryIndex READ primaryIndex NOTIFY signalsChanged)
    Q_PROPERTY(int secondaryIndex READ secondaryIndex NOTIFY signalsChanged)
    Q_PROPERTY(QString comparisonStatus READ comparisonStatus NOTIFY plotsChanged)
    Q_PROPERTY(QVariantMap stats READ stats NOTIFY statsChanged)

  public:
    explicit Archive(Window *window);
    Range range() const;
    void resetDevice();
    QJsonObject historyView() const;
    QAbstractItemModel *rows() const;
    SampleSelection *sheet() const { return selection; }
    QVariantMap currentSample() const;
    QString beginText() const { return start; }
    QString endText() const { return end; }
    bool validRange() const;
    int preset() const { return minutes; }
    QStringList fields() const;
    QVariantList pointOptions() const;
    QVariantList selectedFields() const;
    bool raw() const { return useRaw; }
    bool plotVisible() const { return showPlot; }
    void setPlotVisible(bool visible);
    Plot *historyPlot() const;
    QString summary() const { return message; }
    bool querying() const { return loading; }
    bool hasData() const;
    int historyCurveCount() const { return historyLines.size(); }
    int comparisonCurveCount() const { return lineCount; }
    QVariantList records() const { return entries; }
    int selectedRecord() const { return primary; }
    QVariantList comparedRecords() const;
    bool comparisonVisible() const { return experimentView["visible"].toBool(true); }
    void setComparisonVisible(bool visible);
    QVariantList comparisonPoints() const { return pointChoices; }
    QVariantList selectedComparisonFields() const;
    QVariantList comparisonPlots() const { return cards; }
    bool manualPair() const { return paired; }
    int timeAlignment() const;
    void setTimeAlignment(int mode);
    QVariantList offsets() const;
    QStringList primaryFields() const;
    QStringList secondaryFields() const;
    int primaryIndex() const { return firstChoice; }
    int secondaryIndex() const { return secondChoice; }
    QString comparisonStatus() const { return comparisonMessage; }
    QVariantMap stats() const { return storage; }

    void resetHistoryZoom();
    void resetComparisonZoom();
    Q_INVOKABLE void attachHistory(QObject *plot);
    Q_INVOKABLE void attachComparison(QObject *plot, int index);
    Q_INVOKABLE QColor comparisonColor(int index) const;
    Q_INVOKABLE void setOffset(int order, double milliseconds);
    Q_INVOKABLE void resetOffsets();
    Q_INVOKABLE bool setZeroAt(int order, double x);
    Q_INVOKABLE void openHistory();
    Q_INVOKABLE void recent(int duration);
    Q_INVOKABLE void editRange(const QString &begin, const QString &until);
    Q_INVOKABLE void query();
    Q_INVOKABLE void setSelectedFields(const QVariantList &indices);
    Q_INVOKABLE int columnWidth(int column) const;
    Q_INVOKABLE void saveColumnWidth(int column, int width);
    Q_INVOKABLE void resetColumnWidths();
    Q_INVOKABLE void setRaw(bool enabled);
    Q_INVOKABLE void exportRange();
    Q_INVOKABLE void exportSheet();
    Q_INVOKABLE void saveExperiment(const QString &id, const QString &name, const QString &notes,
                                    bool locked);
    Q_INVOKABLE void loadExperiments();
    Q_INVOKABLE void selectRecord(int index);
    Q_INVOKABLE void toggleComparison(int index);
    Q_INVOKABLE void clearComparisons();
    Q_INVOKABLE void setComparisonFields(const QVariantList &indices);
    Q_INVOKABLE void setManualPair(bool enabled);
    Q_INVOKABLE void selectSignal(bool other, int index);
    Q_INVOKABLE void exportExperiment();
    Q_INVOKABLE void removeExperiment();
    Q_INVOKABLE void info();
    Q_INVOKABLE void checkpoint();
    Q_INVOKABLE void cleanup();

  signals:
    void deviceReset();
    void periodChanged();
    void fieldsChanged();
    void previewChanged();
    void plotVisibleChanged();
    void currentSampleChanged();
    void recordsChanged();
    void comparisonSelectionChanged();
    void comparisonFieldsChanged();
    void comparisonVisibleChanged();
    void alignmentChanged();
    void signalsChanged();
    void plotsChanged();
    void experimentSaved();
    void statsChanged();

  private:
    using Fields = QList<SampleGrid::Column>;
    struct ComparisonGraph {
        SampleGrid::Column field;
        QMap<int, Trace> lines; // experiment order -> original UTC samples
        QPointer<Plot> plot;
    };
    Window *w;
    QPointer<Plot> chart;
    HistoryTable *model;
    SampleSelection *selection;
    QString start, end, message;
    qint64 startMs = -1, endMs = -1;
    QStringList selectedKeys;
    QJsonObject columnWidths, experimentView;
    void saveHistoryView();
    void saveExperimentView();
    int minutes = 60;
    bool useRaw = false, loading = false, showPlot = true;
    QList<SampleGrid::Column> available;
    QHash<QString, int> fieldIndices;
    int fieldIndex(const QString &key) const;
    QList<Trace> historyLines;
    QList<ComparisonGraph> graphs;
    QVariantList cards, pointChoices;
    int lineCount = 0;
    int queryVersion = 0, chartVersion = 0, recordVersion = 0, fieldsVersion = 0, comparisonVersion = 0;
    QList<Experiment> list;
    QVariantList entries;
    int primary = -1;
    QList<int> members;
    QList<Fields> recordFields;
    Fields combined, second;
    QStringList pointIds;
    bool paired = false;
    QString comparisonMessage;
    int firstChoice = -1, secondChoice = -1;
    QVariantMap storage;
    void setRecent(int duration);
    void invalidateHistory();
    void plotHistory(bool reloadTable = true);
    void exportData(Range r);
    void loadFields();
    void plotComparison();
    void updateHistory(QList<Trace> lines);
    void clearGraphs(const QString &status);
    void drawComparison(ComparisonGraph &graph);
    void refreshAlignment();
    qint64 offset(int order) const;
    void rebuildPair(const QString &reference);
    void changeMembers(QList<int> selection);
};
} // namespace ps
