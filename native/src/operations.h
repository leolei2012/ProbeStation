#pragma once
#include "domain.h"
namespace ps {
using Reply = std::function<void(QJsonValue, QString)>;
using Call = std::function<void(QString, QJsonObject, Reply)>;
class Window;
class Assistant;
class Gateway;
class Operations : public QObject {
    friend class Window;
    Window *w;
    Gateway *gateway = nullptr;
    Assistant *ai = nullptr;
    struct Recording {
        QString id;
        QJsonObject request;
        QList<QJsonObject> samples;
        qint64 start = 0, next = 0, fired = 0;
        bool done = false;
        QString reason;
        std::optional<double> previous;
    };
    QMap<QString, Recording> sessions;
    void tick();
    void record(QString name, QJsonObject p, Reply done);
    void run(QString name, QJsonObject args, Reply reply);
    void design(QString name, const QJsonObject &args, Reply reply);
    static QJsonArray designTools();
    void rest(QString action, QJsonObject args, Reply reply);
    void firmwareRequest(QString action, QJsonObject args, Reply reply);
    struct ExportTask {
        QJsonObject info;
        std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false);
    };
    QMap<QString, ExportTask> exports;
    void exportRequest(QString action, QJsonObject args, Reply reply);
    static QString revision(const Device &);
    static qint64 instant(QJsonValue value);
    std::shared_ptr<std::atomic_bool> cancelUpgrade;
    QJsonObject upgradeStatus{{"state", "idle"}};
    struct ServiceSettings {
        bool enabled = false, lan = false, writable = false;
        int restPort = 9090, mcpPort = 9091;
        bool operator==(const ServiceSettings &) const = default;
        QString validate() const;
        QString load(const QString &root, bool &resetAccess);
        QString save(const QString &root) const;
    } services;
    QTimer serviceRetry;
    QString serviceError;
    void restoreServices();
    void refreshServices();
    bool listen(const ServiceSettings &settings, QString &error);
    void disconnectServices();
    QString applyServices(const ServiceSettings &next, bool restart = false);

  public:
    void configure();
    explicit Operations(Window *window);
    void attach(Assistant *assistant);
    void publish(const Batch &batch);
    void call(QString name, QJsonObject args, Reply reply);
    static QJsonArray tools(bool localDebug = false);
    static bool changes(QString name);
    static QJsonObject reading(const Reading &r);
};
} // namespace ps
