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
    void workbookSchedule() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto d = Device::example();
        auto &g = d.groups[0];
        g.count = 2300;
        g.interval = 712;
        g.priority = 3;
        g.enabled = false;
        g.points.last().address = g.start + 2299;
        const auto path = dir.filePath("轮询点位表.xlsx");
        exportPoints(d, path);
        auto groups = importPoints(path);
        QCOMPARE(groups.size(), 1);
        QCOMPARE(groups[0].priority, 3);
        QCOMPARE(groups[0].interval, 712);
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
        QCOMPARE(peer.frames.size(), 1);
        QCOMPARE(peer.connections, 1);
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
        QSignalSpy data(&c, &Channel::samples);
        c.start();
        QTRY_VERIFY(!data.isEmpty());
        QCOMPARE(peer.connections, 2);
        QVERIFY(peer.frames.size() >= 3);
    }
};
QTEST_MAIN(PollingTests)
#include "polling_tests.moc"
