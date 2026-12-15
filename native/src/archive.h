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
    Q_PROPERTY(int selectedRecord READ selectedRecord NOTIFY recordsChanged)
    Q_PROPERTY(QStringList comparisons READ comparisons NOTIFY recordsChanged)
    Q_PROPERTY(int comparison READ comparison NOTIFY recordsChanged)
    Q_PROPERTY(QStringList primaryFields READ primaryFields NOTIFY signalsChanged)
    Q_PROPERTY(QStringList secondaryFields READ secondaryFields NOTIFY signalsChanged)
    Q_PROPERTY(int primaryIndex READ primaryIndex NOTIFY signalsChanged)
    Q_PROPERTY(int secondaryIndex READ secondaryIndex NOTIFY signalsChanged)
    Q_PROPERTY(QString comparisonStatus READ comparisonStatus NOTIFY signalsChanged)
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
    int comparisonCurveCount() const { return comparisonLines.size(); }
    QVariantList records() const { return entries; }
    int selectedRecord() const { return primary; }
    QStringList comparisons() const { return options; }
    int comparison() const { return secondary + 1; }
    QStringList primaryFields() const;
    QStringList secondaryFields() const;
    int primaryIndex() const { return firstChoice; }
    int secondaryIndex() const { return secondChoice; }
    QString comparisonStatus() const { return comparisonMessage; }
    QVariantMap stats() const { return storage; }

    void resetHistoryZoom();
    void resetComparisonZoom();
    Q_INVOKABLE void attachHistory(QObject *plot);
    Q_INVOKABLE void attachComparison(QObject *plot);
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
    Q_INVOKABLE void compareWith(int index);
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
    void signalsChanged();
    void experimentSaved();
    void statsChanged();

  private:
    using Fields = QList<QPair<QString, QString>>;
    Window *w;
    QPointer<Plot> chart, comparisonChart;
    HistoryTable *model;
    SampleSelection *selection;
    QString start, end, message;
    QStringList selectedKeys;
    QJsonObject columnWidths, experimentView;
    void saveHistoryView();
    void saveExperimentView();
    int minutes = 60;
    bool useRaw = false, loading = false, showPlot = true;
    QList<SampleGrid::Column> available;
    QHash<QString, int> fieldIndices;
    int fieldIndex(const QString &key) const;
    QList<Trace> historyLines, comparisonLines;
    int queryVersion = 0, chartVersion = 0, recordVersion = 0, fieldsVersion = 0, comparisonVersion = 0;
    QList<Experiment> list;
    QVariantList entries;
    QStringList options;
    int primary = -1, secondary = -1;
    Fields first, second;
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
    void updateComparison(QList<Trace> lines);
};
} // namespace ps
