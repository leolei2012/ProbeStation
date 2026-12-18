#pragma once
#include <QtCore>
#include <optional>

namespace ps {
struct Rule {
    QString op, message;
    double threshold = 0;
    bool triggered(double x) const;
};
struct Point {
    QString key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString name, type = "uint16", unit;
    int address = 0, decimals = -1;
    qint64 quantity = 1;
    double factor = 1, offset = 0;
    QJsonObject labels;
    QList<Rule> alarms;
};
struct Group {
    QString name = "保持寄存器";
    int unit = 1, fc = 3, start = 0, count = 1, interval = 0;
    bool enabled = true;
    QList<Point> points;
    int priority = 2;
    int frameLimit = 0; // Read quantity in registers or bits. Zero uses the Modbus limit.
    int chunkGap = -1;  // ms between successive reads of this group. -1 follows the project.
};
struct Device {
    int id = 0;
    QString name, transport = "tcp", host = "127.0.0.1", path, parity = "none";
    int port = 502, baud = 115200, stop = 1, bits = 8, slaveId = 1;
    int interval = 1000, timeout = 1000;
    QString pollMode = "cycle";
    int frameGap = -1, readRetries = 0, retryDelay = 50, connectRetry = 5000;
    int autoResetFailThreshold = 3, autoResetCooldown = 5000;
    bool readbackAfterWrite = true;
    bool slave = false, archived = false;
    QList<Group> groups;
    QString endpoint() const;
    bool sourceChanged(const Device &other) const {
        return transport != other.transport || slave != other.slave || slaveId != other.slaveId ||
               host != other.host || port != other.port || path != other.path;
    }
    int unit(const Group &g) const { return slave ? slaveId : g.unit; }
    QString validate() const;
    QJsonObject json() const;
    static Device parse(const QJsonObject &obj);
    static Device example();
};
struct Reading {
    int device = 0, unit = 0, fc = 0, address = 0;
    qint64 time = 0;
    QString key, name, raw, display, unitText, alarm, words, quality, batchId;
    double number = 0, physical = 0;
    bool valid = false;
};
using Words = QList<quint16>;
using Batch = QList<Reading>;
QStringList types();
int width(QString type);
Reading decode(const Device &, const Group &, const Point &, Words words, qint64 ms);
std::optional<Words> encode(QString type, QString text);
QString hex(int address);
QString clockText(qint64 ms, bool withDate = false);
} // namespace ps
Q_DECLARE_METATYPE(ps::Batch)
