#include "channel.h"
#include "polling_bus.h"
#include <cmath>
#include <utility>

namespace ps {
static void configure(QSerialPort &port, const Device &d) {
    port.setPortName(d.path);
    port.setBaudRate(d.baud);
    port.setDataBits(QSerialPort::DataBits(d.bits));
    port.setParity(d.parity == "even"  ? QSerialPort::EvenParity
                   : d.parity == "odd" ? QSerialPort::OddParity
                                       : QSerialPort::NoParity);
    port.setStopBits(d.stop == 2 ? QSerialPort::TwoStop : QSerialPort::OneStop);
}

bool Channel::canShare(const Device &a, const Device &b) {
    return a.transport == "rtu" && b.transport == "rtu" && !a.slave && !b.slave && a.baud == b.baud &&
           a.bits == b.bits && a.parity == b.parity && a.stop == b.stop;
}

// Channels live on the same event loop. One physical RTU master owns the
// serial port; logical devices join a FIFO at frame boundaries, including retries.
class RtuBus final : public QObject {
    inline static QHash<QString, RtuBus *> ports;
    QString key;
    QSet<Channel *> members;
    RtuQueue turns;
    QTimer wake;
    QElapsedTimer clock;

    void schedule() {
        int delay = turns.delay(clock.elapsed());
        if (delay < 0)
            wake.stop();
        else
            wake.start(delay);
    }

  public:
    QSerialPort port;
    int failures = 0;
    explicit RtuBus(QString path) : key(std::move(path)) {
        clock.start();
        wake.setSingleShot(true);
        wake.setTimerType(Qt::PreciseTimer);
        connect(&wake, &QTimer::timeout, this, [this] {
            if (auto *owner = turns.grant(clock.elapsed()))
                owner->pump();
            else
                schedule();
        });
        connect(&port, &QSerialPort::readyRead, this, [this] {
            if (auto *owner = turns.current())
                owner->receive(&port);
            else {
                port.readAll();
                turns.strayBytes(clock.elapsed());
                schedule();
            }
        });
    }
    static QString join(Channel *c) {
        QString key = c->d.path.trimmed();
#ifdef Q_OS_WIN
        key = key.toUpper();
        if (key.startsWith(R"(\\.\)"))
            key.remove(0, 4);
#endif
        auto *b = ports.value(key);
        if (b && !Channel::canShare(c->d, (*b->members.cbegin())->d))
            return "同一总线的串口参数必须一致";
        if (!b) {
            b = new RtuBus(key);
            configure(b->port, c->d);
            if (!b->port.open(QIODevice::ReadWrite)) {
                auto message = b->port.errorString();
                delete b;
                return message;
            }
            ports.insert(key, b);
            connect(
                &b->port, &QSerialPort::errorOccurred, b,
                [b](QSerialPort::SerialPortError e) {
                    if (e != QSerialPort::NoError && !b->members.isEmpty())
                        b->reset(b->port.errorString());
                },
                Qt::QueuedConnection);
        }
        b->members.insert(c);
        c->bus = b;
        return {};
    }
    bool acquire(Channel *c, int continuationGap) {
        if (turns.acquire(c, frameGapMs(c->d), continuationGap))
            return true;
        if (!wake.isActive())
            schedule();
        return false;
    }
    void release(Channel *c) {
        turns.release(c, clock.elapsed());
        schedule();
    }
    void leave(Channel *c) {
        release(c);
        turns.forget(c);
        members.remove(c);
        c->bus = nullptr;
        if (members.isEmpty()) {
            ports.remove(key);
            port.close();
            deleteLater();
        }
    }
    void reset(const QString &reason, bool rebuilding = false) {
        // Detach all clients before allowing the next frame. Their queued
        // writes are discarded by fail(), never carried across this reopen.
        while (!members.isEmpty())
            (*members.cbegin())->fail(reason, rebuilding);
    }
};
Channel::Channel(Device profile, QObject *parent)
    : QObject(parent), d(std::move(profile)), memory(d.slave ? d : Device{}) {
    tick.setSingleShot(true);
    timeout.setSingleShot(true);
    reconnect.setSingleShot(true);
    for (auto *timer : {&tick, &timeout, &reconnect})
        timer->setTimerType(Qt::PreciseTimer);
    connect(&reconnect, &QTimer::timeout, this, &Channel::open);
    connect(&tick, &QTimer::timeout, this, &Channel::pump);
    connect(&timeout, &QTimer::timeout, this, [this] {
        if (d.slave) {
            buffers[&serial].clear();
            return;
        }
        if (pending != -1)
            complete(MasterHealth::Reply::Timeout, "等待响应超时");
        else
            fail("连接超时");
    });
    connect(&socket, &QTcpSocket::connected, this, [this] {
        timeout.stop();
        online = true;
        health.opened();
        publishStatus();
        pump();
    });
    connect(&socket, &QTcpSocket::errorOccurred, this, [this] {
        if (active && !reconnect.isActive())
            fail(socket.errorString());
    });
    connect(&socket, &QTcpSocket::readyRead, this, [this] { receive(&socket); });
    connect(&serial, &QSerialPort::readyRead, this, [this] { receive(&serial); });
    connect(&serial, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError e) {
        if (active && online && e != QSerialPort::NoError)
            fail(serial.errorString());
    });
    connect(&server, &QTcpServer::newConnection, this, [this] {
        while (auto *client = server.nextPendingConnection()) {
            ++clients;
            connect(client, &QTcpSocket::readyRead, this, [this, client] { receive(client); });
            connect(client, &QTcpSocket::disconnected, this, [this, client] {
                clients = qMax(0, clients - 1);
                buffers.remove(client);
                client->deleteLater();
            });
        }
    });
}
Channel::~Channel() {
    blockSignals(true);
    stop();
}

void Channel::start() {
    if (active)
        return;
    auto problem = d.validate();
    if (!problem.isEmpty()) {
        emit status(problem, true);
        return;
    }
    active = true;
    since.start();
    plan.reset(d);
    health.reset(d.groups.size());
    alarmsByGroup.fill(0, d.groups.size());
    summary = {};
    lastFrameEnd = -1;
    retryAt = nextReset = 0;
    attempts = failures = 0;
    open();
}

void Channel::publishStatus() {
    const auto next = health.describe(d);
    if (summary == next)
        return;
    summary = next;
    emit status(summary.detail, summary.bad());
}

void Channel::open() {
    if (!active)
        return;
    if (d.transport == "demo") {
        online = true;
        emit status("模拟运行", false);
        pump();
    } else if (isRtu()) {
        if (d.slave) {
            configure(serial, d);
            if (!serial.open(QIODevice::ReadWrite)) {
                fail(serial.errorString());
                return;
            }
        } else {
            const auto error = RtuBus::join(this);
            if (!error.isEmpty()) {
                fail(error);
                return;
            }
        }
        online = true;
        if (d.slave) {
            emit status("正在监听", false);
            publishMemory();
        } else {
            health.opened();
            publishStatus();
            pump();
        }
    } else if (d.slave) {
        QHostAddress host;
        if (!host.setAddress(d.host)) {
            fail("监听地址无效");
            return;
        }
        if (!server.listen(host, d.port)) {
            fail(server.errorString());
            return;
        }
        online = true;
        emit status("正在监听 · 等待主站", false);
        publishMemory();
    } else {
        // A retry in progress does not prove that the previous error has cleared.
        publishStatus();
        timeout.start(d.timeout);
        socket.connectToHost(d.host, d.port);
    }
}
void Channel::disconnectLink() {
    const bool uncertain = pending == -2, unsent = queued.has_value();
    online = false;
    alarmsByGroup.fill(0);
    tick.stop();
    timeout.stop();
    pending = -1;
    reading = -1;
    attempts = 0;
    retryAt = 0;
    chunks.clear();
    queued.reset();
    if (bus)
        bus->leave(this);
    socket.abort();
    server.close();
    if (serial.isOpen())
        serial.close();
    for (auto *client : server.findChildren<QTcpSocket *>())
        client->abort();
    buffers.clear();
    if (uncertain)
        emit written("没有有效回执，写入结果未知。请先读回核对。", false);
    else if (unsent)
        emit written("连接停止，排队的写入没有发送。", false);
}
void Channel::stop() {
    active = false;
    reconnect.stop();
    disconnectLink();
}
void Channel::fail(QString error, bool rebuilding) {
    if (!active)
        return;
    if (d.slave) {
        stop();
        emit status((isRtu() ? "串口异常 · " : "TCP 监听异常 · ") + error, true);
    } else {
        if (pending >= 0)
            plan.frame(pending, since.elapsed() - sentAt, attempts > 0, false);
        if (reading >= 0)
            plan.finish(d, reading, since.elapsed(), false);
        reconnect.start(d.connectRetry);
        disconnectLink();
        error += QString(" · %1 ms 后重连").arg(d.connectRetry);
        health.disconnected(rebuilding ? QString() : error, rebuilding);
        publishStatus();
    }
    emit diagnostic(error);
}

bool Channel::setPaused(int group, bool pause) {
    if (d.slave || group < 0 || group >= d.groups.size())
        return false;
    if (d.groups[group].enabled == !pause)
        return true;
    d.groups[group].enabled = !pause;
    if (!active)
        return true;
    if (d.transport != "demo") {
        health.record(group, MasterHealth::Reply::Waiting);
        publishStatus();
    }
    if (alarmsByGroup.at(group))
        emit alarmCountChanged();
    if (!pause)
        plan.resume(group);
    if (pause && queued && group == writeGroup) {
        queued.reset();
        emit written("分组已暂停，排队的写入没有发送。", false);
    }
    if (pending == -1 && online)
        tick.start(0);
    return true;
}

void Channel::trace(bool sending, QByteArrayView b) {
    emit diagnostic(clockText(QDateTime::currentMSecsSinceEpoch()) + (sending ? "  TX  " : "  RX  ") +
                    b.toByteArray().toHex(' ').toUpper());
}
int Channel::alarmCount() const {
    int count = 0;
    for (int i = 0; i < alarmsByGroup.size(); ++i)
        if (alarmsByGroup.at(i) && groupFresh(i))
            count += alarmsByGroup.at(i);
    return count;
}
void Channel::publish(int group, const Words &w) {
    const auto &g = d.groups.at(group);
    const qint64 time = QDateTime::currentMSecsSinceEpoch();
    Batch batch;
    int count = 0;
    for (const auto &p : g.points) {
        batch << decode(d, g, p, w.mid(p.address - g.start, width(p.type)), time);
        if (!batch.last().alarm.isEmpty())
            ++count;
    }
    // Background projects have no Live model. Only notify the rail on a count change.
    const bool changed = std::exchange(alarmsByGroup[group], count) != count;
    if (!batch.isEmpty())
        emit samples(batch);
    if (changed && active)
        emit alarmCountChanged();
}
void Channel::publishMemory() {
    for (int i = 0; active && i < d.groups.size(); ++i) {
        const auto &g = d.groups.at(i);
        if (g.enabled)
            publish(i, memory.values(g.fc, g.start, g.count));
    }
}
void Channel::pump() {
    if (!active || !online || d.slave || pending != -1)
        return;
    const qint64 now = since.elapsed();
    if (reading >= 0 && !d.groups[reading].enabled) {
        reading = -1;
        chunks.clear();
        attempts = 0;
        retryAt = 0;
    }
    qint64 wait = 0;
    int group = reading;
    if (!queued && group < 0)
        group = plan.next(d, now, wait);
    if (!queued && wait < 0) {
        if (bus)
            bus->release(this);
        return;
    }
    // Choose the gap at dispatch time. A queued write, retry or paused group
    // can replace a continuation while its timer is still pending.
    const bool continuation = !queued && reading >= 0 && !chunks.isEmpty() && !attempts;
    const int chunkGap = continuation ? chunkGapMs(d, d.groups.at(reading).chunkGap) : -1;
    if (lastFrameEnd >= 0) {
        const int gap = continuation ? chunkGap : frameGapMs(d);
        wait = qMax(wait, lastFrameEnd + gap - now);
    }
    if (!queued)
        wait = qMax(wait, retryAt - now);
    if (wait > 0) {
        if (bus)
            bus->release(this);
        tick.start(int(wait));
        return;
    }
    if (bus && !bus->acquire(this, chunkGap))
        return;

    if (queued) {
        current = *queued;
        queued.reset();
        pending = -2;
        // A write between chunks invalidates the partial snapshot.
        if (reading >= 0) {
            plan.resume(reading);
            reading = -1;
            chunks.clear();
            attempts = 0;
            retryAt = 0;
        }
    } else {
        if (reading < 0)
            plan.begin(group, now);
        const auto &g = d.groups.at(group);
        if (d.transport == "demo") {
            double t = now / 1000.;
            Words w(g.count, 0);
            for (int i = 0; i < g.count; ++i)
                w[i] = g.fc <= 2 ? (int(t) % 2)
                       : i == 0  ? int(480 + 90 * sin(t * .34))
                       : i == 1  ? int(1460 + 280 * sin(t * .34))
                       : i == 2  ? int(3120 + 40 * sin(t * 1.1))
                                 : 1;
            plan.finish(d, group, now, true);
            publish(group, w);
            if (active)
                tick.start(0);
            return;
        }
        pending = reading = group;
        int offset = int(chunks.size());
        int count = plan.frameSize(group, offset);
        current = {0, g.unit, mb::read(g.fc, g.start + offset, count)};
    }
    tx = (tx + 1) & 65535;
    current.tx = tx;
    auto bytes = mb::pack(current, isRtu());
    sentAt = now;
    timeout.start(d.timeout);
    QIODevice *io = bus ? static_cast<QIODevice *>(&bus->port) : &socket;
    if (io->write(bytes) != bytes.size()) {
        if (online)
            fail("发送失败");
        return;
    }
    trace(true, bytes);
}

void Channel::complete(MasterHealth::Reply outcome, QString error, const Words &data) {
    const bool retryable = outcome != MasterHealth::Reply::Exception;
    timeout.stop();
    if (bus)
        bus->release(this);
    buffers.clear();
    const qint64 now = since.elapsed();
    lastFrameEnd = now;
    const int previous = std::exchange(pending, -1);
    if (previous == -2) {
        if (error.isEmpty() && d.readbackAfterWrite && d.groups.at(writeGroup).enabled)
            plan.readback(writeGroup);
        emit written(error.isEmpty() ? "设备已应答写入"
                                     : (error.startsWith("Modbus") ? error : error + "，写入结果未知"),
                     error.isEmpty());
    } else if (previous >= 0) {
        const auto &g = d.groups.at(previous);
        plan.frame(previous, now - sentAt, attempts > 0, error.isEmpty());
        if (!error.isEmpty() && retryable && g.enabled && attempts < d.readRetries) {
            ++attempts;
            retryAt = now + d.retryDelay;
            emit diagnostic(
                QString("%1 · %2 · 读重试 %3/%4").arg(g.name, error).arg(attempts).arg(d.readRetries));
        } else {
            retryAt = 0;
            attempts = 0;
            if (error.isEmpty())
                chunks += data;
            if (!error.isEmpty() || !g.enabled || chunks.size() >= g.count) {
                reading = -1;
                plan.finish(d, previous, now, error.isEmpty());
                const Words values = std::exchange(chunks, Words{});
                // Reopening a shared physical port must be based on link-wide
                // failures. A healthy station proves the bus is responding.
                const bool changed = g.enabled && health.record(previous, outcome, error);
                int &streak = bus ? bus->failures : failures;
                if (error.isEmpty()) {
                    streak = 0;
                    if (g.enabled)
                        publish(previous, values);
                } else {
                    emit diagnostic(g.name + " · " + error);
                    if (!active)
                        return;
                    // A protocol exception proves the peer is responding.
                    streak = retryable ? streak + 1 : 0;
                    if (d.autoResetFailThreshold > 0 && streak >= d.autoResetFailThreshold &&
                        now >= nextReset) {
                        nextReset = now + d.autoResetCooldown;
                        streak = 0;
                        QString reason = g.name + " · " + error + " · 连续失败，重建连接";
                        if (bus)
                            bus->reset(reason, true);
                        else
                            fail(reason, true);
                        return;
                    }
                }
                if (active && changed)
                    publishStatus();
            }
        }
    }
    if (active && online)
        tick.start(0);
}
void Channel::receive(QIODevice *port) {
    if (!active)
        return;
    // Publishing a batch may synchronously stop the channel and clear its buffers.
    auto buf = buffers.take(port);
    buf += port->readAll();
    while (active && !buf.isEmpty()) {
        mb::Frame f;
        auto r = mb::take(buf, isRtu(), d.slave, f);
        if (r == mb::Result::Partial) {
            buffers.insert(port, std::move(buf));
            if (isRtu() && d.slave)
                timeout.start(d.timeout);
            return;
        }
        if (r == mb::Result::Bad) {
            trace(false, buf);
            buf.clear();
            if (!d.slave)
                complete(MasterHealth::Reply::BadFrame, "帧格式或 CRC 校验失败");
            else if (!isRtu())
                static_cast<QTcpSocket *>(port)->disconnectFromHost();
            return;
        }
        trace(false, mb::pack(f, isRtu()));
        if (d.slave) {
            if (f.unit != d.slaveId)
                continue;
            ++requests;
            f.pdu = memory.answer(f.pdu);
            auto bytes = mb::pack(f, isRtu());
            trace(true, bytes);
            if (port->write(bytes) != bytes.size()) {
                if (isRtu())
                    fail("从站应答发送失败");
                else
                    static_cast<QTcpSocket *>(port)->abort();
                return;
            }
            if (!active)
                return;
            publishMemory();
            if (active)
                emit status("正在监听 · 已收到请求", false);
            continue;
        }
        if (pending == -1 || (!isRtu() && f.tx != current.tx) || f.unit != current.unit)
            continue;
        Words data;
        QString error = mb::check(current.pdu, f.pdu, data);
        const auto outcome = error.isEmpty() ? MasterHealth::Reply::Valid
                             : error.startsWith("Modbus") ? MasterHealth::Reply::Exception
                                                          : MasterHealth::Reply::Invalid;
        complete(outcome, error, data);
        return;
    }
}
QString Channel::submit(int group, int index, const Words &w, bool multiple) {
    if (!active || !online || d.transport == "demo")
        return "设备未连接";
    if (group < 0 || group >= d.groups.size())
        return "分组无效";
    const auto &g = d.groups[group];
    if (!g.enabled || index < 0 || index >= g.points.size())
        return "点位无效";
    const auto &p = g.points[index];
    if (w.size() != width(p.type) || (g.fc <= 2 && w.first() > 1))
        return "值超出范围";
    if (d.slave) {
        if (!memory.update(g.fc, p.address, w))
            return "不在从站映射范围内";
        publishMemory();
        emit written("从站内存已更新", true);
        return {};
    }
    if (pending == -2 || queued)
        return "上一次写入正在处理";
    auto pdu = mb::write(g.fc, p.address, w, multiple);
    if (pdu.isEmpty())
        return "该点位不支持写入";
    queued = mb::Frame{0, g.unit, pdu};
    writeGroup = group;
    if (pending == -1)
        tick.start(0);
    return {};
}
} // namespace ps
