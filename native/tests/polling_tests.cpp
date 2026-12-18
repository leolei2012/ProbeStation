#include "channel.h"
#include "polling_bus.h"
#include "sheets.h"
#include <QtTest>
using namespace ps;

class Peer : public QTcpServer {
  public:
    QList<mb::Frame> frames;
    QList<qint64> times;
    int connections = 0;
    QElapsedTimer clock;
    std::function<void(QTcpSocket *, mb::Frame)> respond;
    Peer() {
        clock.start();
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *s = nextPendingConnection();
            ++connections;
            connect(s, &QTcpSocket::readyRead, s, [this, s, buf = QByteArray()]() mutable {
                buf += s->readAll();
                mb::Frame f;
                while (mb::take(buf, false, true, f) == mb::Result::Ok) {
                    frames << f;
                    times << clock.elapsed();
                    respond(s, f);
                }
            });
        });
    }
    Device device() {
        Device d = Device::example();
        d.transport = "tcp";
        d.port = serverPort();
        d.interval = 60000;
        d.timeout = 500;
        d.connectRetry = 30;
        return d;
    }
    static void answer(QTcpSocket *s, mb::Frame f, QByteArray pdu) {
        f.pdu = pdu;
        s->write(mb::pack(f, false));
    }
};

class PollingTests : public QObject {
    Q_OBJECT
  private slots:
    void serialHealth() {
        // Exercise the same RTU status transitions without touching a user's COM port.
        Device d = Device::example();
        d.transport = "rtu";
        d.path = "COM7";
        using Reply = MasterHealth::Reply;
        MasterHealth health;
        health.reset(1);
        health.opened();
        auto s = health.describe(d);
        QCOMPARE(s.link, "串口已打开");
        QCOMPARE(s.modbus, "Modbus 等待响应");
        QCOMPARE(s.headline, "等待响应");
        QVERIFY(!health.fresh(0));
        QVERIFY(health.record(0, Reply::Timeout, "等待响应超时"));
        QVERIFY(!health.record(0, Reply::Timeout, "等待响应超时"));
        s = health.describe(d);
        QVERIFY(s.ready && !s.linkError && s.bad());
        QCOMPARE(s.link, "串口已打开");
        QCOMPARE(s.modbus, "Modbus 无响应");
        QCOMPARE(s.groupFailures.size(), 1);
        QCOMPARE(s.groupFailures.first().name, d.groups.first().name);
        QCOMPARE(s.groupFailures.first().reason, "等待响应超时");
        QVERIFY(s.detail.contains("运行状态 · 从站 1 / FC3 · 等待响应超时"));
        health.disconnected({}, true);
        QCOMPARE(health.describe(d).link, "串口重连中");
        QCOMPARE(health.describe(d).modbus, "Modbus 无响应");
        QCOMPARE(health.describe(d).headline, "Modbus 无响应");
        health.opened();
        QCOMPARE(health.describe(d).headline, "Modbus 无响应");
        QCOMPARE(health.describe(d).detail, s.detail);
        QVERIFY(health.describe(d).groupFailures == s.groupFailures);
        health.record(0, Reply::BadFrame, "CRC");
        QCOMPARE(health.describe(d).modbus, "Modbus 帧校验失败");
        health.record(0, Reply::Exception, "异常码 02");
        QCOMPARE(health.describe(d).modbus, "Modbus 异常响应");
        health.record(0, Reply::Valid);
        QVERIFY(health.fresh(0) && !health.describe(d).bad());
        health.disconnected("端口被占用", false);
        s = health.describe(d);
        QCOMPARE(s.link, "串口异常");
        QCOMPARE(s.headline, "串口异常");
        QCOMPARE(s.modbus, "Modbus 待连接");
        QVERIFY(!s.ready && s.linkError && s.detail.contains("端口被占用"));
        health.opened();
        QVERIFY(!health.fresh(0) && health.describe(d).bad());
        health.record(0, Reply::Valid);
        QVERIFY(!health.describe(d).bad());
        QCOMPARE(health.describe(d).modbus, "Modbus 正常");
        QCOMPARE(health.describe(d).headline, "通信正常");
    }

    void independentGroups() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        d.timeout = 65;
        d.interval = 30;
        d.autoResetFailThreshold = 0;
        auto silent = d.groups.first();
        silent.unit = 2;
        silent.name = "回读";
        for (auto &point : silent.points)
            point.key += "-2";
        d.groups.append(silent);
        bool recovered = false;
        mb::Memory m(d);
        peer.respond = [&](QTcpSocket *s, mb::Frame f) {
            if (f.unit != 2 || recovered)
                Peer::answer(s, f, m.answer(f.pdu));
        };
        Channel c(d);
        QSignalSpy data(&c, &Channel::samples), status(&c, &Channel::status);
        c.start();
        QTRY_COMPARE(c.masterStatus().failed, 1);
        QCOMPARE(c.masterStatus().modbus, "Modbus 异常 1/2 组");
        QVERIFY(c.masterStatus().detail.contains("回读 · 从站 2 / FC3"));
        QVERIFY(c.groupFresh(0) && !c.groupFresh(1));
        status.clear();
        const auto samples = data.size();
        QVERIFY(c.setPaused(1, false));
        QTRY_VERIFY(data.size() >= samples + 3);
        QVERIFY(status.isEmpty());
        QVERIFY(c.setPaused(1, true));
        QCOMPARE(c.masterStatus().modbus, "Modbus 正常");
        QCOMPARE(c.masterStatus().enabled, 1);
        QVERIFY(c.masterStatus().groupFailures.isEmpty());
        QVERIFY(c.setPaused(1, false));
        QVERIFY(!c.groupFresh(1));
        QTRY_COMPARE(c.masterStatus().failed, 1);
        recovered = true;
        QTRY_COMPARE(c.masterStatus().modbus, "Modbus 正常");
        QVERIFY(c.groupFresh(0) && c.groupFresh(1));
    }

    void settings() {
        Device d = Device::example();
        d.transport = "rtu";
        d.path = "COM99";
        d.readRetries = 3;
        d.frameGap = 1;
        d.retryDelay = 100;
        d.connectRetry = 600;
        d.autoResetCooldown = 1000;
        d.autoResetFailThreshold = 4;
        d.pollMode = "step";
        d.readbackAfterWrite = false;
        d.groups[0].priority = 1;
        d.groups[0].interval = 50;
        d.groups[0].frameLimit = 2;
        d.groups[0].chunkGap = 12;
        QVERIFY(d.validate().isEmpty());
        QCOMPARE(Device::parse(d.json()).json(), d.json());
        auto other = d;
        other.groups[0].unit = 2;
        QVERIFY(Channel::canShare(d, other));
        other.slave = true;
        QVERIFY(!Channel::canShare(d, other));
        QVERIFY(!other.json().contains("pollMode"));
        other.slave = false;
        other.parity = "even";
        QVERIFY(!Channel::canShare(d, other));
        QCOMPARE(frameGapMs(d), 4);
        d.baud = 9600;
        QCOMPARE(frameGapMs(d), 5);
        d.frameGap = -1;
        QCOMPARE(frameGapMs(d), 20);
        QCOMPARE(chunkGapMs(d, -1), d.interval);
        QCOMPARE(chunkGapMs(d, 0), 5);
        QCOMPARE(chunkGapMs(d, 12), 12);
        d.pollMode = "cycle";
        QCOMPARE(chunkGapMs(d, -1), 20);
        d.frameGap = 75;
        QCOMPARE(chunkGapMs(d, -1), 75);
        QCOMPARE(chunkGapMs(d, 10), 10);
        d.groups[0].chunkGap = 5001;
        QVERIFY(!d.validate().isEmpty());
        d.groups[0].chunkGap = -2;
        QVERIFY(!d.validate().isEmpty());
        d.groups[0].chunkGap = 0;
        QCOMPARE(Device::parse(d.json()).groups[0].chunkGap, 0);
        auto legacy = d.json();
        auto group = legacy["groups"].toArray().first().toObject();
        group.remove("chunkGap");
        legacy["groups"] = QJsonArray{group};
        QCOMPARE(Device::parse(legacy).groups[0].chunkGap, -1);
        d.readRetries = 6;
        QVERIFY(!d.validate().isEmpty());
    }
    void sharedBus() {
        // No physical COM port. Drive exactly the same arbiter as RtuBus with
        // an artificial monotonic clock and three unstarted logical masters.
        Channel first(Device{}), second(Device{}), third(Device{});
        RtuQueue queue;
        QVERIFY(!queue.acquire(&first, 4));
        QVERIFY(!queue.acquire(&second, 20));
        QVERIFY(!queue.acquire(&second, 20)); // duplicate wakeup
        QCOMPARE(queue.grant(0), &first);
        QVERIFY(queue.acquire(&first, 4));
        QVERIFY(!queue.grant(50));
        queue.release(&first, 51);
        QVERIFY(!queue.acquire(&third, 4));
        QVERIFY(!queue.acquire(&first, 4));
        QCOMPARE(queue.delay(51), 20);
        QVERIFY(!queue.grant(70));
        QCOMPARE(queue.grant(71), &second);
        queue.release(&third, 72); // cancelled while waiting
        queue.release(&second, 73);
        QCOMPARE(queue.delay(74), 19);
        queue.strayBytes(85);
        QVERIFY(!queue.grant(104));
        QCOMPARE(queue.grant(105), &first);
        queue.release(&first, 106);
        QCOMPARE(queue.delay(106), -1);
    }
    void sharedBusChunkTiming() {
        Channel a(Device{}), b(Device{});
        RtuQueue queue;
        queue.acquire(&a, 50);
        QCOMPARE(queue.grant(0), &a);
        queue.release(&a, 10);
        queue.acquire(&a, 50, 6);
        QCOMPARE(queue.delay(10), 6);
        QCOMPARE(queue.grant(16), &a);
        queue.release(&a, 18);
        queue.acquire(&b, 20);
        queue.acquire(&a, 50, 6);
        QCOMPARE(queue.delay(18), 50);
        QCOMPARE(queue.grant(68), &b);
        queue.release(&b, 70);
        // A different master has used the bus. A's custom gap cannot shorten the turnaround.
        QCOMPARE(queue.delay(70), 50);
        QCOMPARE(queue.grant(120), &a);
        queue.release(&a, 125);
        queue.acquire(&a, 50, 6);
        queue.strayBytes(126);
        QCOMPARE(queue.delay(126), 50);
    }
    void workbookSchedule() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto d = Device::example();
        auto &g = d.groups[0];
        g.count = 2300;
        g.interval = 712;
        g.frameLimit = 32;
        g.chunkGap = 23;
        g.priority = 3;
        g.enabled = false;
        g.points.last().address = g.start + 2299;
        const auto path = dir.filePath("轮询点位表.xlsx");
        exportPoints(d, path);
        auto groups = importPoints(path);
        QCOMPARE(groups.size(), 1);
        QCOMPARE(groups[0].priority, 3);
        QCOMPARE(groups[0].interval, 712);
        QCOMPARE(groups[0].frameLimit, 32);
        QCOMPARE(groups[0].chunkGap, 23);
        QCOMPARE(groups[0].enabled, false);
        QCOMPARE(groups[0].count, 2300);
        QCOMPARE(groups[0].points.last().address, g.start + 2299);
        d.transport = "tcp";
        d.slave = true;
        d.slaveId = 7;
        exportPoints(d, path);
        groups = importPoints(path);
        QCOMPARE(groups[0].unit, 7);
        QCOMPARE(groups[0].interval, 0);
        QCOMPARE(groups[0].priority, 2);
        QCOMPARE(groups[0].frameLimit, 0);
        QCOMPARE(groups[0].chunkGap, -1);
        QCOMPARE(groups[0].enabled, false);
    }
    void deadlines() {
        Device d;
        Group fast, slow;
        fast.priority = 1;
        fast.interval = 5;
        slow.priority = 3;
        d.groups = {slow, fast};
        PollPlan plan;
        plan.reset(d);
        qint64 wait;
        QCOMPARE(plan.next(d, 0, wait), 1);
        plan.begin(1, 0);
        plan.finish(d, 1, 2, true);
        QCOMPARE(plan.next(d, 10, wait), 0); // earliest deadline beats priority
        plan.begin(0, 10);
        plan.finish(d, 0, 11, true);
        QCOMPARE(plan.next(d, 11, wait), 1);
        plan.begin(1, 11);
        plan.finish(d, 1, 12, true);
        QCOMPARE(plan.next(d, 13, wait), -1);
        QCOMPARE(wait, 4);
        plan.readback(0);
        QCOMPARE(plan.next(d, 13, wait), 0);
        d.pollMode = "step";
        plan.reset(d);
        plan.begin(1, 0);
        plan.finish(d, 1, 3, true);
        QCOMPARE(plan.next(d, 4, wait), -1);
        QCOMPARE(wait, d.interval - 1);
        plan.readback(1);
        QCOMPARE(plan.next(d, 4, wait), 1);
        plan.begin(1, 4);
        plan.finish(d, 1, 5, true);
        QCOMPARE(plan.next(d, 1005, wait), 0);
        d.groups[0].enabled = false;
        QCOMPARE(plan.next(d, 1005, wait), 1);
        d.slave = true;
        QCOMPARE(plan.next(d, 1005, wait), -1);
        QCOMPARE(wait, -1);
    }
    void measurements() {
        auto d = Device::example();
        PollPlan p;
        p.reset(d);
        p.begin(0, 0);
        p.frame(0, 100, false, false);
        p.frame(0, 10, true, true);
        p.finish(d, 0, 120, true);
        const auto stats = p.stats(200);
        QCOMPARE(stats["readLoadPercent"].toDouble(), 55.);
        QCOMPARE(stats["groups"].toArray().first().toObject()["meanResponseMs"].toDouble(), 10.);
    }
    void retries() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        Device d = peer.device();
        d.timeout = 70;
        d.retryDelay = 35;
        d.readRetries = 2;
        mb::Memory m(d);
        peer.respond = [&](QTcpSocket *s, mb::Frame f) {
            if (peer.frames.size() > 1)
                Peer::answer(s, f, m.answer(f.pdu));
        };
        QList<qint64> sent;
        Channel c(d);
        // Measure the sender's retry clock. Queued readyRead callbacks can bunch up under load.
        connect(&c, &Channel::diagnostic, &c, [&](const QString &line) {
            if (line.contains("  TX  "))
                sent << peer.clock.elapsed();
        });
        QSignalSpy data(&c, &Channel::samples);
        c.start();
        QTRY_COMPARE(data.size(), 1);
        QCOMPARE(peer.frames.size(), 2);
        QCOMPARE(sent.size(), 2);
        QVERIFY(sent[1] - sent[0] >= d.timeout + d.retryDelay - 10);
        QVERIFY(peer.frames[0].tx != peer.frames[1].tx);
        const auto group = c.pollStats()["groups"].toArray().first().toObject();
        QCOMPARE(c.masterStatus().modbus, "Modbus 正常");
        QCOMPARE(group["retries"].toInt(), 1);
        QCOMPARE(group["successes"].toInt(), 1);
    }
    void exceptionIsFinal() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        d.readRetries = 3;
        d.autoResetFailThreshold = 1;
        d.retryDelay = 1;
        peer.respond = [](QTcpSocket *s, mb::Frame f) { Peer::answer(s, f, QByteArray::fromHex("8302")); };
        Channel c(d);
        QSignalSpy status(&c, &Channel::status);
        c.start();
        QTRY_VERIFY(!status.isEmpty() && status.last().first().toString().contains("异常码"));
        QTest::qWait(100);
        QCOMPARE(c.masterStatus().link, "TCP 已连接");
        QCOMPARE(c.masterStatus().modbus, "Modbus 异常响应");
        QCOMPARE(peer.frames.size(), 1);
        QCOMPARE(peer.connections, 1);
    }
    void frameLimits() {
        auto d = Device::example();
        d.transport = "tcp";
        auto &g = d.groups[0];
        for (int fc : {1, 2, 3, 4}) {
            g.fc = fc;
            const int cap = fc < 3 ? 2000 : 125;
            g.frameLimit = 0;
            g.count = cap;
            QCOMPARE(planFrames(g).size(), 1);
            g.count = cap + 1;
            const auto automatic = planFrames(g);
            QCOMPARE(automatic.size(), 2);
            QCOMPARE(automatic.value(0), cap);
            QCOMPARE(automatic.value(cap), 1);
            g.frameLimit = cap + 1;
            QVERIFY(!d.validate().isEmpty());
            g.frameLimit = -1;
            QVERIFY(!d.validate().isEmpty());
            g.frameLimit = 32;
            g.count = 70;
            const auto custom = planFrames(g);
            QCOMPARE(custom.size(), 3);
            QCOMPARE(custom.value(0), 32);
            QCOMPARE(custom.value(32), 32);
            QCOMPARE(custom.value(64), 6);
        }
        auto &wide = g.points.first();
        wide.type = "float64";
        wide.address = g.start + 30;
        QCOMPARE(planFrames(g).value(0), 30);
        g.frameLimit = 3;
        QVERIFY(d.validate().contains(wide.name));
        g.frameLimit = 4;
        QVERIFY(d.validate().isEmpty());
        auto another = wide;
        another.key = "overlap";
        ++another.address;
        g.points << another;
        QVERIFY(planFrames(g).isEmpty());
        QVERIFY(d.validate().contains("重叠"));
    }
    void chunkSpacing() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        d.frameGap = 65;
        d.groups[0].frameLimit = 2;
        d.groups[0].chunkGap = 160;
        Group other;
        other.start = 0x4000;
        other.count = 2;
        other.frameLimit = 1;
        Point point;
        point.address = other.start + 1;
        other.points << point;
        d.groups << other;
        mb::Memory m(d);
        peer.respond = [&](QTcpSocket *s, mb::Frame f) { Peer::answer(s, f, m.answer(f.pdu)); };
        Channel c(d);
        QSignalSpy samples(&c, &Channel::samples);
        c.start();
        QTRY_COMPARE(samples.size(), 2);
        QCOMPARE(peer.frames.size(), 4);
        QCOMPARE(peer.frames[2].pdu, mb::read(3, other.start, 1));
        QVERIFY(peer.times[1] - peer.times[0] >= 155);
        QVERIFY(peer.times[2] - peer.times[1] >= 60);
        QVERIFY(peer.times[3] - peer.times[2] >= 60);
    }
    void fasterChunksInStepMode() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        d.frameGap = 4000;
        d.pollMode = "step";
        d.groups[0].frameLimit = 2;
        d.groups[0].chunkGap = 25;
        mb::Memory m(d);
        peer.respond = [&](QTcpSocket *s, mb::Frame f) { Peer::answer(s, f, m.answer(f.pdu)); };
        Channel c(d);
        QSignalSpy samples(&c, &Channel::samples);
        c.start();
        QTRY_COMPARE_WITH_TIMEOUT(samples.size(), 1, 1800);
        QCOMPARE(peer.frames.size(), 2);
        QVERIFY(peer.times[1] - peer.times[0] >= 20);
        QVERIFY(peer.times[1] - peer.times[0] < d.frameGap);
    }
    void writePreemptsChunkGap() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        d.frameGap = 45;
        d.groups[0].frameLimit = 2;
        d.groups[0].chunkGap = 5000;
        mb::Memory m(d);
        peer.respond = [&](QTcpSocket *s, mb::Frame f) { Peer::answer(s, f, m.answer(f.pdu)); };
        Channel c(d);
        QSignalSpy samples(&c, &Channel::samples), written(&c, &Channel::written);
        c.start();
        QTRY_COMPARE(peer.frames.size(), 1);
        QVERIFY(c.submit(0, 0, {42}, false).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(written.size(), 1, 1800);
        QTRY_COMPARE_WITH_TIMEOUT(peer.frames.size(), 3, 1800);
        QVERIFY(samples.isEmpty());
        QCOMPARE(peer.frames[1].pdu[0], char(6));
        QCOMPARE(peer.frames[2].pdu, peer.frames[0].pdu);
        QVERIFY(peer.times[1] - peer.times[0] >= 40);
        QVERIFY(peer.times[2] - peer.times[1] >= 40);
    }
    void customReadFrames() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        auto &g = d.groups.first();
        g.count = 70;
        g.frameLimit = 32;
        g.points.last().address = g.start + 69;
        d.readRetries = 1;
        d.timeout = 120;
        mb::Memory m(d);
        QVERIFY(m.update(g.fc, g.start + 69, {42}));
        peer.respond = [&](QTcpSocket *s, mb::Frame f) {
            // Lose the second response once. No partial values may reach the UI.
            if (peer.frames.size() != 2)
                Peer::answer(s, f, m.answer(f.pdu));
        };
        Channel c(d);
        QSignalSpy data(&c, &Channel::samples);
        c.start();
        QTRY_COMPARE(data.size(), 1);
        QCOMPARE(peer.frames.size(), 4);
        QCOMPARE(peer.frames[0].pdu, mb::read(3, g.start, 32));
        QCOMPARE(peer.frames[1].pdu, mb::read(3, g.start + 32, 32));
        QCOMPARE(peer.frames[2].pdu, peer.frames[1].pdu);
        QCOMPARE(peer.frames[3].pdu, mb::read(3, g.start + 64, 6));
        QCOMPARE(data.first().first().value<Batch>().last().raw, "42");
    }
    void chunked() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        auto &g = d.groups[0];
        g.count = 130;
        g.points[0].address = g.start + 124;
        g.points[0].type = "uint32";
        mb::Memory m(d);
        QVERIFY(m.update(g.fc, g.start + 124, {1, 2}));
        peer.respond = [&](QTcpSocket *s, mb::Frame f) { Peer::answer(s, f, m.answer(f.pdu)); };
        Channel c(d);
        QSignalSpy data(&c, &Channel::samples);
        c.start();
        QTRY_COMPARE(data.size(), 1);
        QCOMPARE(peer.frames.size(), 2);
        QCOMPARE(peer.frames[0].pdu, mb::read(g.fc, g.start, 124));
        QCOMPARE(peer.frames[1].pdu, mb::read(g.fc, g.start + 124, 6));
        QCOMPARE(data.first().first().value<Batch>().first().raw, "65538");
    }
    void writePolicy_data() {
        QTest::addColumn<bool>("readback");
        QTest::newRow("enabled") << true;
        QTest::newRow("disabled") << false;
    }
    void writePolicy() {
        QFETCH(bool, readback);
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        d.readbackAfterWrite = readback;
        d.frameGap = 40;
        mb::Memory m(d);
        peer.respond = [&](QTcpSocket *s, mb::Frame f) { Peer::answer(s, f, m.answer(f.pdu)); };
        Channel c(d);
        QSignalSpy data(&c, &Channel::samples), ack(&c, &Channel::written);
        c.start();
        QTRY_COMPARE(data.size(), 1);
        QVERIFY(c.submit(0, 0, {42}, false).isEmpty());
        QTRY_COMPARE(ack.size(), 1);
        QVERIFY(ack.first().last().toBool());
        if (readback) {
            QTRY_COMPARE(data.size(), 2);
            QCOMPARE(data.last().first().value<Batch>().first().raw, "42");
            QVERIFY(peer.times[2] - peer.times[1] >= 35);
        } else
            QTest::qWait(130);
        QCOMPARE(peer.frames.size(), readback ? 3 : 2);
    }
    void noWriteReplay() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        d.interval = 80;
        d.readRetries = 3;
        mb::Memory m(d);
        int writes = 0;
        peer.respond = [&](QTcpSocket *s, mb::Frame f) {
            if (f.pdu[0] == 6) {
                ++writes;
                s->abort();
            } else
                Peer::answer(s, f, m.answer(f.pdu));
        };
        Channel c(d);
        QSignalSpy data(&c, &Channel::samples), ack(&c, &Channel::written);
        c.start();
        QTRY_COMPARE(data.size(), 1);
        QVERIFY(c.submit(0, 0, {1}, false).isEmpty());
        QTRY_COMPARE(ack.size(), 1);
        QVERIFY(!ack.first().last().toBool());
        QTRY_VERIFY(peer.connections >= 2 && data.size() >= 3);
        QCOMPARE(writes, 1);
        QCOMPARE(ack.size(), 1);
    }
    void autoReset() {
        Peer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost, 0));
        auto d = peer.device();
        d.interval = 25;
        d.timeout = 50;
        d.autoResetFailThreshold = 2;
        mb::Memory m(d);
        peer.respond = [&](QTcpSocket *s, mb::Frame f) {
            if (peer.connections > 1)
                Peer::answer(s, f, m.answer(f.pdu));
        };
        Channel c(d);
        QSignalSpy data(&c, &Channel::samples), status(&c, &Channel::status);
        c.start();
        QTRY_VERIFY(!data.isEmpty());
        bool timedOut = false, rebuilding = false, reopened = false;
        for (const auto &event : status) {
            const auto text = event.first().toString();
            if (text.contains("Modbus 正常"))
                break;
            timedOut |= text.contains("Modbus 无响应");
            if (timedOut) {
                QVERIFY(event.last().toBool());
                QVERIFY(text.contains("Modbus 无响应"));
                rebuilding |= text.contains("TCP 重连中");
                reopened |= rebuilding && text.contains("TCP 已连接");
            }
        }
        QVERIFY(timedOut && reopened);
        QCOMPARE(c.masterStatus().modbus, "Modbus 正常");
        QCOMPARE(peer.connections, 2);
        QVERIFY(peer.frames.size() >= 3);
    }
};
QTEST_MAIN(PollingTests)
#include "polling_tests.moc"
