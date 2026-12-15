#pragma once
#include "domain.h"
#include <QQuickItem>
#include <QQmlEngine>

namespace ps {
class Probe : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString deviceName READ get_name NOTIFY changed)
    Q_PROPERTY(bool dark READ get_dark NOTIFY changed)
    Q_PROPERTY(bool running READ get_running NOTIFY changed)
    Q_PROPERTY(bool online READ get_online NOTIFY changed)
    Q_PROPERTY(QVariantList points READ get_points NOTIFY changed)
    Q_PROPERTY(QVariantMap byAddress READ get_byAddress NOTIFY changed)
    Q_PROPERTY(QVariantMap byKey READ get_byKey NOTIFY changed)
    Q_PROPERTY(QVariantMap byName READ get_byName NOTIFY changed)
  public:
    QString get_name() const { return name; }
    bool get_dark() const { return dark; }
    bool get_running() const { return running; }
    bool get_online() const { return online; }
    QVariantList get_points() const { return points; }
    QVariantMap get_byAddress() const { return byAddress; }
    QVariantMap get_byKey() const { return byKey; }
    QVariantMap get_byName() const { return byName; }
    void refresh(const Device &device, const QHash<QString, Reading> &latest, bool running, bool online,
                 const QSet<int> &paused, bool dark);
    QString name;
    bool dark = true, running = false, online = false;
    QVariantList points;
    QVariantMap byAddress, byKey, byName;
    Q_INVOKABLE void requestWrite(const QString &key);
  signals:
    void changed();
    void writeRequested(QString key);
};

// One independent engine per imported dashboard. No main-window or service objects in its context.
class Panels : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList names READ names NOTIFY changed)
    Q_PROPERTY(int current READ current NOTIFY changed)
    Q_PROPERTY(bool external READ external NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
  public:
    explicit Panels(const QString &root, QWidget *window);
    ~Panels() override;
    void setDevice(const Device &device);
    static QJsonObject example(int slot);
    bool trusted(const QString &source) const;
    bool applyDesign(const QJsonObject &data);
    void invalidate(int id) { availability.remove(id); }
    void refresh(const QHash<QString, Reading> &latest, bool running, bool online, const QSet<int> &paused,
                 bool dark);
    QStringList names() const;
    int current() const { return index; }
    bool external() const { return index > 2; }
    bool loaded() const { return item; }
    bool available() const { return device.id > 0 && (componentBoard || exampleIndex || !entries.isEmpty()); }
    bool availableFor(int deviceId) const;
    void enableWidgets();
    bool importFromFile(const QString &path);
    QString error() const { return problem; }
    QJsonObject projectData() const;
    static bool validate(const QJsonObject &data);
    void setProjectData(const QJsonObject &data);
    Q_INVOKABLE void detach();
    Q_INVOKABLE void attach(QObject *host);
    Q_INVOKABLE void select(int choice);
    Q_INVOKABLE void importFile();
    Q_INVOKABLE void reload();
    bool reloadProject(const QJsonObject &entry);
    Q_INVOKABLE void remove();
    Q_INVOKABLE void browse();
    Q_INVOKABLE void dismiss();
  signals:
    void changed();
    void errorChanged();
    void writeRequested(QString key);

  private:
    QWidget *window;
    Device device;
    Probe probe;
    QSettings settings;
    QPointer<QQuickItem> host, item;
    std::unique_ptr<QQmlEngine> engine;
    int index = 0;
    int exampleIndex = 0;
    bool componentBoard = false;
    mutable QHash<int, bool> availability;
    QJsonArray entries;
    QJsonObject templates;
    QString problem;
    QString exampleDir() const;
    void persist();
    void release();
    void resize();
    bool fail(QString reason);
    bool launch(int choice, const QJsonObject &entry);
    bool readFile(const QString &path, bool replace);
};
} // namespace ps
