#pragma once
#include "protocol.h"
#include "masterhealth.h"
#include "polling.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QSerialPort>

namespace ps {
class RtuBus;
class Channel : public QObject {
    Q_OBJECT
    friend class RtuBus;
    Device d;
    mb::Memory memory;
    QTcpSocket socket;
    QTcpServer server;
    QSerialPort serial; // slave only; masters share a bus
    RtuBus *bus = nullptr;
    QTimer tick, timeout, reconnect;
    QElapsedTimer since;
    PollPlan plan;
    MasterHealth health;
    MasterHealth::Status summary;
    QList<int> alarmsByGroup;
    void publishStatus();
    int pending = -1, tx = 0, reading = -1, attempts = 0, failures = 0;
    int writeGroup = -1;
    qint64 lastFrameEnd = -1, retryAt = 0, sentAt = 0, nextReset = 0;
    Words chunks;
    bool active = false, online = false;
    qint64 requests = 0;
    int clients = 0;
    mb::Frame current;
    std::optional<mb::Frame> queued;
    QHash<QIODevice *, QByteArray> buffers;
    bool isRtu() const { return d.transport == "rtu"; }
    void open();
    void disconnectLink();
    void pump();
    void receive(QIODevice *port);
    void trace(bool sending, QByteArrayView b);
    void fail(QString error, bool rebuilding = false);
    void complete(MasterHealth::Reply outcome, QString error, const Words &data = {});
    void publish(int group, const Words &w);
    void publishMemory();

  public:
    explicit Channel(Device profile, QObject *parent = nullptr);
    ~Channel() override;
    static bool canShare(const Device &a, const Device &b);
    bool setPaused(int group, bool pause);
    bool paused(int group) const { return group >= 0 && group < d.groups.size() && !d.groups[group].enabled; }
    qint64 requestCount() const { return requests; }
    int clientCount() const { return clients; }
    int alarmCount() const;
    QJsonObject pollStats() const { return plan.stats(since.isValid() ? since.elapsed() : 0); }
    void start();
    void stop();
    bool running() const { return active; }
    const MasterHealth::Status &masterStatus() const { return summary; }
    bool groupFresh(int group) const {
        return active && online && !paused(group) &&
               (d.slave || d.transport == "demo" || health.fresh(group));
    }
    bool hasPendingWrite() const { return pending == -2 || queued.has_value(); }
    int port() const { return server.serverPort(); }
    QString submit(int group, int point, const Words &words, bool multiple);
  signals:
    void samples(ps::Batch batch);
    void status(QString text, bool error);
    void alarmCountChanged();
    void diagnostic(QString line);
    void written(QString message, bool ok);
};
} // namespace ps
