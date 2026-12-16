#pragma once
#include "domain.h"
#include <QColor>

namespace ps {
class Window;
class Plot;
class Channel;
class WriteDialog;

class Live final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString filterText READ filterText WRITE setFilterText NOTIFY filterChanged)
    Q_PROPERTY(bool onlyAlarms READ onlyAlarms WRITE setOnlyAlarms NOTIFY filterChanged)
    Q_PROPERTY(bool onlySelected READ onlySelected WRITE setOnlySelected NOTIFY filterChanged)
    Q_PROPERTY(QString alarmText READ alarmText NOTIFY alarmsChanged)
    Q_PROPERTY(int alarmCount READ alarmCount NOTIFY alarmsChanged)
    Q_PROPERTY(bool allFolded READ allFolded NOTIFY foldChanged)
    Q_PROPERTY(int traceCount READ traceCount NOTIFY curvesChanged)
    Q_PROPERTY(bool plotVisible READ plotVisible WRITE setPlotVisible NOTIFY plotVisibleChanged)
    Q_PROPERTY(bool useRaw READ useRaw WRITE setUseRaw NOTIFY curvesChanged)

  public:
    explicit Live(Window *window);
    void selectDevice();
    QJsonObject viewState() const;
    void updateCommunication(const Device &d) { profile = d; }
    void refresh();
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString filterText() const { return filter; }
    void setFilterText(QString text);
    bool onlyAlarms() const { return alarmsOnly; }
    void setOnlyAlarms(bool on);
    bool onlySelected() const { return selectedOnly; }
    void setOnlySelected(bool on);
    int alarmCount() const { return alerts.size(); }
    QString alarmText() const { return alerts.join("\n"); }
    bool allFolded() const;
    int traceCount() const { return curves.size(); }
    bool plotVisible() const { return showPlot; }
    void setPlotVisible(bool visible);
    bool useRaw() const { return raw; }
    int windowSeconds() const { return seconds; }
    void setWindowSeconds(int value);
    void setUseRaw(bool on);
    Q_INVOKABLE void showAlarms();
    Q_INVOKABLE void fold(int group);
    Q_INVOKABLE void foldAll(bool closed);
    Q_INVOKABLE void pauseGroup(int group, bool paused);
    Q_INVOKABLE QColor traceColor(int index) const;
    Q_INVOKABLE void toggleCurve(QString key);
    Q_INVOKABLE void clearCurves();
    Q_INVOKABLE void attachPlot(QObject *item);
    Plot *currentPlot() const;
    Q_INVOKABLE void copyPoint(QString key, bool nameOnly = false);
    Q_INVOKABLE void writePoint(QString key);
    bool deliverWriteResult(Channel *channel, const QString &message, bool ok);

  signals:
    void filterChanged();
    void foldChanged();
    void curvesChanged();
    void plotVisibleChanged();
    void alarmsChanged();
    void deviceReset();

  private:
    enum Role {
        KindHeader = Qt::UserRole + 1,
        GroupIndex,
        PointKey,
        RowName,
        GroupDetail,
        LastSample,
        Folded,
        CanPause,
        Paused,
        EnabledGroup,
        PointAddress,
        DecimalAddress,
        DataType,
        RawText,
        DisplayText,
        AlarmText,
        WarningCount,
        Fresh,
        Flash,
        CurveIndex,
        CanWrite
    };
    struct Row {
        int group, point;
    };
    struct Value {
        QString raw, display, warning;
        qint64 flashEnd = 0;
    };
    struct Section {
        QList<Value> values;
        QList<int> matches;
        QString detail;
        qint64 last = 0;
        int warnings = 0;
        bool paused = false, pausable = false, fresh = false, writable = false;
    };
    Window *w;
    Device profile;
    QPointer<Plot> plot;
    QPointer<Channel> writingChannel;
    QPointer<WriteDialog> writingDialog;
    QList<Section> sections;
    QHash<QString, Row> byKey;
    QList<Row> visibleRows;
    QSet<int> folded;
    QString filter;
    QStringList alerts, curves;
    static constexpr int defaultWindowSeconds = 600;
    int seconds = defaultWindowSeconds;
    bool alarmsOnly = false, selectedOnly = false, raw = false, showPlot = true;
    QElapsedTimer clock;
    QTimer flashTimer;

    void rebuildRows();
    void resetRows();
    void applyFilters();
    void updateReadings(bool reset);
    void updatePlot(bool reset);
    void saveCurves();
    void saveView();
    void changed(const QList<int> &roles);
};
} // namespace ps
