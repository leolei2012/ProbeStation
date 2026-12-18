#pragma once
#include "channel.h"
#include "config.h"
#include "history.h"
#include "liveseries.h"
#include <QMainWindow>
#include <QThreadPool>
#include <future>

class QToolButton;
class QCheckBox;
class QPlainTextEdit;
class QQuickWidget;
class QDockWidget;

namespace ps {
class Operations;
class Live;
class Archive;
class Board;
class Panels;
class Hmi;
class SystemTray;
class Projects;

class Window : public QMainWindow {
    Q_OBJECT
    Q_PROPERTY(bool dark READ isDark NOTIFY themeChanged)
    Q_PROPERTY(int selected READ deviceId NOTIFY selectionChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY selectionChanged)
    Q_PROPERTY(QString endpoint READ endpoint NOTIFY selectionChanged)
    Q_PROPERTY(bool archived READ isArchived NOTIFY selectionChanged)
    Q_PROPERTY(bool slave READ isSlave NOTIFY selectionChanged)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(bool failed READ hasFailure NOTIFY stateChanged)
    Q_PROPERTY(bool canStart READ canStart NOTIFY stateChanged)
    Q_PROPERTY(QString stateText READ stateText NOTIFY stateChanged)
    Q_PROPERTY(QVariantList deviceList READ deviceList NOTIFY devicesChanged)
    Q_PROPERTY(QVariantMap projectStates READ projectStates NOTIFY projectStatesChanged)
    Q_PROPERTY(int page READ pageIndex NOTIFY pageChanged)
    Q_PROPERTY(QStringList pageTitles READ pageTitles CONSTANT)
    Q_PROPERTY(bool fullScreen READ isFullScreen NOTIFY presentationChanged)
    Q_PROPERTY(bool sidebar READ hasSidebar WRITE setSidebar NOTIFY sidebarChanged)
    Q_PROPERTY(int sidebarWidth READ sideWidth WRITE setSideWidth NOTIFY widthChanged)
    friend class Operations;
    friend class Live;
    friend class Archive;
    friend class Projects;
    friend class Hmi;
    Hmi *hmi = nullptr;
    Projects *projects = nullptr;
    Operations *ops = nullptr;
    QQuickWidget *surface = nullptr;
    Live *liveData = nullptr;
    Archive *archive = nullptr;
    Board *board = nullptr;
    Panels *panels = nullptr;
    QDockWidget *logDock = nullptr, *aiDock = nullptr, *railDock = nullptr, *curveDock = nullptr;
    QDockWidget *historyDock = nullptr, *experimentDock = nullptr;
    QToolButton *enlargeCurve = nullptr, *statsButton = nullptr;
    int normalCurveHeight = 0;
    bool historyDockSized = false, experimentDockSized = false;
    QToolButton *networkStatus, *persistence, *contextStatus, *linkStatus, *warningStatus;
    QPlainTextEdit *diagnostics;
    QCheckBox *pause;
    QString root;
    Config config;
    History history;
    QThreadPool pool, writerPool;
    std::shared_future<void> lastSave;
    QMap<int, Device> devices;
    QHash<int, Channel *> connections;
    QHash<int, QString> states;
    QHash<int, QHash<QString, Reading>> latest;
    QHash<int, QHash<QString, LiveSeries>> series;
    QHash<int, QStringList> logs;
    QSet<int> failed, storageErrors;
    Batch pending, failedBatches;
    int inFlight = 0, selected = 0;
    bool saving = false, dark = true, dirty = false, closing = false;
    bool backingUp = false, busy = false;
    QTimer flushTimer, redraw, saveNotice;
    qint64 lastSavedSample = 0;
    int page = 0, railWidth = 228;
    bool rail = true, previousMaximized = false, importingPanel = false;
    QMenu *viewMenu = nullptr, *settingsMenu = nullptr, *hmiSwitcher = nullptr;
    SystemTray *tray = nullptr;
    QByteArray normalDocks;
    QJsonObject defaultWorkspace;
    QTimer workspaceTimer;
    bool restoringWorkspace = true;
    QJsonObject workspaceView() const;
    void restoreWorkspace();
    void scheduleWorkspace();
    void saveWorkspace();
    QVariantList deviceRows;
    QVariantMap rowStates;
    QVariantMap projectState(int id) const;
    void refreshProjectState(int id);
    QList<int> order;
    void theme(bool);
    void build();
    bool loadQuick(QString &error);
    void populate(int id, int target = -1);
    void rebuildRows();
    bool saveProfile(Device &device, QString &error);
    void selectDevice(int id, int target = -1);
    bool canToggle(int id) const;
    QString connectionConflict(const Device &device) const;
    void toggleDevice(int id);
    void updateState();
    void refreshFooter();
    void refreshBoard();
    bool finishDraft();
    void projectSettings();
    void openProjectFolder(int id);
    void communicationSettings();
    void newProject();
    void archiveDevice();
    void addDemo();
    void importProfiles();
    void exportProfiles();
    void buildWorkspaceDocks();
    void syncWorkspaceDocks();
    void expandCurve(bool expanded);
    bool eventFilter(QObject *watched, QEvent *event) override;
    void buildViewMenu();
    void buildHmiMenu(QMenu *menu);
    void populateHmiSwitcher();
    void pointFile(bool save);
    void maintenanceSettings();
    void maintenance();
    void backupProject();
    void batchExport();
    void restoreBackup();
    void onSamples(Batch batch);
    void flush();
    void drainStorage();
    void log(int id, const QString &line);
    void notify(const QString &text, bool error = false);
    Range range() const;
    void loadExperiments();
    void work(std::function<void()> job);
    void post(std::function<void()> callback);
    void closeEvent(QCloseEvent *) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
#endif

  public:
    explicit Window(QString directory);
    ~Window() override;
    bool initialize(QString &error);
    void enableTray();
    bool isDark() const { return dark; }
    int deviceId() const { return selected; }
    int pageIndex() const { return page; }
    QStringList pageTitles() const { return {"实时观测", "HMI", "历史数据", "实验记录", "数据管理", "固件"}; }
    QString deviceName() const { return devices.value(selected).name; }
    QString endpoint() const { return devices.value(selected).endpoint(); }
    QString stateText() const;
    bool isArchived() const { return devices.value(selected).archived; }
    bool isSlave() const { return devices.value(selected).slave; }
    bool running() const { return connections.contains(selected); }
    bool hasFailure() const { return failed.contains(selected); }
    bool canStart() const { return canToggle(selected); }
    QVariantList deviceList() const { return deviceRows; }
    QVariantMap projectStates() const { return rowStates; }
    bool hasSidebar() const { return rail; }
    int sideWidth() const { return railWidth; }
    void setSidebar(bool value);
    void setSideWidth(int value);
    Q_INVOKABLE void action(const QString &name);
    Q_INVOKABLE void managePoints(const QString &pointKey);
    Q_INVOKABLE void go(int index);
    Q_INVOKABLE bool choose(int id);
    Q_INVOKABLE bool navigate(int id, int index);
    Q_INVOKABLE void reorder(int from, int to);
    Q_INVOKABLE void deviceMenu(int id);
    Q_INVOKABLE void setProjectRunning(int id, bool run);
    Q_INVOKABLE void toggleFullScreen();
    Q_INVOKABLE void showHmiSwitcher(QPointF position);
    Q_INVOKABLE void writePoint(const QString &key);
    Q_INVOKABLE QVariantList firmwareFiles() const;
    Q_INVOKABLE QVariantMap firmwareInfo(const QString &file);
    Q_INVOKABLE QVariantMap firmwareStatus() const;
    Q_INVOKABLE QString importFirmware();
    Q_INVOKABLE void firmwareAction(const QString &operation, QString file, QString hash, int unit, int chunk);
    bool openProject(const QString &file);

  signals:
    void hmiCommand(QString command);
    void firmwareChanged();
    void firmwareLibraryChanged();
    void themeChanged();
    void selectionChanged();
    void stateChanged();
    void devicesChanged();
    void projectStatesChanged();
    void pageChanged();
    void presentationChanged();
    void sidebarChanged();
    void toggleProjectNavigation();
    void widthChanged();
};
} // namespace ps
