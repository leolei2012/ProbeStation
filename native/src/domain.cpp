#include "domain.h"
#include "polling.h"
#include <bit>
#include <cmath>

namespace ps {
QString hex(int address) {
    return "0x" + QString::number(address, 16).rightJustified(4, '0').toUpper();
}
QString clockText(qint64 ms, bool date) {
    return QDateTime::fromMSecsSinceEpoch(ms)
        .toString(date ? "yyyy-MM-dd HH:mm:ss.zzz" : "HH:mm:ss.zzz");
}
QStringList types() {
    QStringList base = {"uint16", "int16", "float16", "q15",   "hex16", "bin16",
                        "uint32", "int32", "float32", "q31",   "hex32", "bin32",
                        "uint64", "int64", "float64", "hex64", "bin64"};
    QStringList result = base;
    for (auto &t : base)
        result << t + "-LE";
    return result;
}
int width(QString t) {
    t.remove("-LE");
    return t.endsWith("64") ? 4 : t.endsWith("32") || t == "q31" ? 2 : 1;
}
bool Rule::triggered(double x) const {
    if (op == ">")
        return x > threshold;
    if (op == ">=")
        return x >= threshold;
    if (op == "<")
        return x < threshold;
    if (op == "<=")
        return x <= threshold;
    if (op == "=" || op == "==")
        return x == threshold;
    return op == "!=" && x != threshold;
}
QString Device::endpoint() const {
    if (transport == "demo")
        return "模拟数据 · 本机";
    if (transport == "rtu")
        return "RTU · " + path + " · " + QString::number(baud);
    return "TCP · " + host + ":" + QString::number(port);
}
QString Device::validate() const {
    if (name.trimmed().isEmpty() || groups.isEmpty())
        return "请输入设备名称，并至少配置一组点位。";
    if (transport == "tcp" && (host.trimmed().isEmpty() || port < 1 || port > 65535))
        return "请检查 IP 地址和端口。";
    if (transport == "rtu" && (path.trimmed().isEmpty() || baud <= 0 || (stop != 1 && stop != 2) ||
                               bits < 5 || bits > 8 || !QStringList{"none", "odd", "even"}.contains(parity)))
        return "请检查串口参数。";
    if (!QStringList{"tcp", "rtu", "demo"}.contains(transport) || (slave && transport == "demo"))
        return "不支持的传输方式。";
    if (timeout < 1 || timeout > 600000 || slaveId < 1 || slaveId > 247)
        return "请检查超时和站号。";
    if (!slave &&
        (interval < 1 || interval > 86400000 || (pollMode != "cycle" && pollMode != "step") ||
         frameGap < -1 || frameGap > 5000 || readRetries < 0 || readRetries > 5 || retryDelay < 0 ||
         retryDelay > 5000 || connectRetry < 1 || connectRetry > 60000 || autoResetFailThreshold < 0 ||
         autoResetFailThreshold > 50 || autoResetCooldown < 1 || autoResetCooldown > 60000))
        return "请检查采集周期及轮询策略参数。";
    QSet<QString> keys;
    for (auto &g : groups) {
        if (g.name.trimmed().isEmpty() || g.fc < 1 || g.fc > 4 || unit(g) < 1 || unit(g) > 247 ||
            g.start < 0 || g.start > 65535 || g.count < 1 || g.count > 65536 - g.start)
            return "分组范围、功能码或站号无效 · " + g.name;
        if (!slave && (g.interval < 0 || g.interval > 86400000 || g.priority < 1 || g.priority > 3))
            return "分组周期或优先级无效 · " + g.name;
        if (g.chunkGap < -1 || g.chunkGap > 5000)
            return g.name + " · 拆包间隔应为 0 到 5000 ms，设为 -1 表示跟随工程。";
        for (auto &p : g.points) {
            if (p.address < g.start || p.address > 65535 || p.address + width(p.type) > g.start + g.count ||
                !types().contains(p.type) || (g.fc <= 2 && width(p.type) != 1) || p.key.isEmpty() ||
                keys.contains(p.key) || !std::isfinite(p.factor) || !std::isfinite(p.offset) ||
                p.decimals < -1 || p.decimals > 8)
                return g.name + " · " + p.name + " 点位范围、类型或换算参数无效。";
            keys.insert(p.key);
        }
        if (!slave && (transport != "demo" || g.frameLimit)) {
            QString error;
            if (planFrames(g, &error).isEmpty())
                return g.name + " · " + error;
        }
    }
    return {};
}
Device Device::example() {
    Device d;
    d.name = "压缩机 · 演示";
    d.transport = "demo";
    d.interval = 500;
    Group g;
    g.name = "运行状态";
    g.start = 0x3000;
    g.count = 4;
    QStringList names = {"实际频率", "电机转速", "母线电压", "运行状态"};
    QStringList units = {"Hz", "rpm", "V", ""};
    for (int i = 0; i < 4; ++i) {
        Point p;
        p.address = g.start + i;
        p.name = names[i];
        p.unit = units[i];
        if (i == 0 || i == 2) {
            p.factor = .1;
            p.decimals = 1;
        }
        if (i == 3)
            p.labels = {{"0", "停止"}, {"1", "运行"}};
        g.points << p;
    }
    d.groups << g;
    return d;
}
QJsonObject Device::json() const {
    QJsonArray gs;
    for (auto &g : groups) {
        QJsonArray ps;
        for (auto &p : g.points) {
            QJsonArray rules;
            for (auto &r : p.alarms)
                rules.append(QJsonObject{{"op", r.op}, {"limit", r.threshold}, {"message", r.message}});
            ps.append(QJsonObject{{"key", p.key},
                                  {"name", p.name},
                                  {"type", p.type},
                                  {"unit", p.unit},
                                  {"address", p.address},
                                  {"quantity", p.quantity},
                                  {"factor", p.factor},
                                  {"offset", p.offset},
                                  {"decimals", p.decimals},
                                  {"labels", p.labels},
                                  {"rules", rules}});
        }
        gs.append(QJsonObject{{"name", g.name},
                              {"unit", g.unit},
                              {"fc", g.fc},
                              {"start", g.start},
                              {"count", g.count},
                              {"interval", g.interval},
                              {"priority", g.priority},
                              {"frameLimit", g.frameLimit},
                              {"chunkGap", g.chunkGap},
                              {"enabled", g.enabled},
                              {"points", ps}});
    }
    QJsonObject result{{"name", name},         {"transport", transport},
                       {"host", host},         {"port", port},
                       {"path", path},         {"baud", baud},
                       {"stop", stop},         {"bits", bits},
                       {"parity", parity},     {"slave", slave},
                       {"archived", archived}, {"slaveId", slaveId},
                       {"timeout", timeout},   {"groups", gs}};
    if (!slave) {
        result["interval"] = interval;
        result["pollMode"] = pollMode;
        result["frameGap"] = frameGap;
        result["readRetries"] = readRetries;
        result["retryDelay"] = retryDelay;
        result["connectRetry"] = connectRetry;
        result["autoResetFailThreshold"] = autoResetFailThreshold;
        result["autoResetCooldown"] = autoResetCooldown;
        result["readbackAfterWrite"] = readbackAfterWrite;
    }
    return result;
}
Device Device::parse(const QJsonObject &o) {
    Device d;
    d.name = o["name"].toString();
    d.transport = o["transport"].toString();
    d.host = o["host"].toString();
    d.port = o["port"].toInt();
    d.path = o["path"].toString();
    d.baud = o["baud"].toInt(9600);
    d.stop = o["stop"].toInt(1);
    d.bits = o["bits"].toInt(8);
    d.parity = o["parity"].toString("none");
    d.archived = o["archived"].toBool();
    d.slave = o["slave"].toBool();
    d.slaveId = o["slaveId"].toInt(1);
    d.interval = o["interval"].toInt(1000);
    d.timeout = o["timeout"].toInt(1000);
    d.pollMode = o["pollMode"].toString(d.pollMode);
    d.frameGap = o["frameGap"].toInt(d.frameGap);
    d.readRetries = o["readRetries"].toInt(d.readRetries);
    d.retryDelay = o["retryDelay"].toInt(d.retryDelay);
    d.connectRetry = o["connectRetry"].toInt(d.connectRetry);
    d.autoResetFailThreshold = o["autoResetFailThreshold"].toInt(d.autoResetFailThreshold);
    d.autoResetCooldown = o["autoResetCooldown"].toInt(d.autoResetCooldown);
    d.readbackAfterWrite = o["readbackAfterWrite"].toBool(d.readbackAfterWrite);
    for (auto gv : o["groups"].toArray()) {
        auto v = gv.toObject();
        Group g;
        g.name = v["name"].toString();
        g.unit = v["unit"].toInt();
        g.fc = v["fc"].toInt();
        g.start = v["start"].toInt();
        g.count = v["count"].toInt();
        g.interval = v["interval"].toInt();
        g.priority = v["priority"].toInt(g.priority);
        if (v.contains("frameLimit"))
            g.frameLimit = v["frameLimit"].toInt(-1);
        if (v.contains("chunkGap"))
            g.chunkGap = v["chunkGap"].toInt(-2);
        g.enabled = v["enabled"].toBool(true);
        for (auto pv : v["points"].toArray()) {
            auto j = pv.toObject();
            Point p;
            p.key = j["key"].toString(p.key);
            p.name = j["name"].toString();
            p.type = j["type"].toString();
            p.address = j["address"].toInt();
            p.quantity = j["quantity"].toInteger(1);
            p.unit = j["unit"].toString();
            p.factor = j["factor"].toDouble(1);
            p.offset = j["offset"].toDouble();
            p.decimals = j["decimals"].toInt(-1);
            p.labels = j["labels"].toObject();
            for (auto rv : j["rules"].toArray()) {
                auto r = rv.toObject();
                p.alarms << Rule{r["op"].toString(), r["message"].toString(), r["limit"].toDouble()};
            }
            g.points << p;
        }
        d.groups << g;
    }
    return d;
}

static void order(QString &t, Words &w) {
    if (!t.endsWith("-LE"))
        return;
    t.chop(3);
    if (w.size() == 1)
        w[0] = qbswap(w[0]);
    else
        std::reverse(w.begin(), w.end());
}
Reading decode(const Device &d, const Group &g, const Point &p, Words w, qint64 ms) {
    Reading r;
    r.device = d.id;
    r.unit = d.unit(g);
    r.fc = g.fc;
    r.address = p.address;
    r.key = p.key;
    r.name = p.name;
    r.time = ms;
    r.unitText = p.unit;
    if (w.size() != width(p.type))
        return r;
    for (auto word : w)
        r.words += (r.words.isEmpty() ? "" : " ") + hex(word);
    QString t = p.type;
    order(t, w);
    quint64 u = 0;
    for (auto word : w)
        u = u * 65536 + word;
    int bits = w.size() * 16;
    auto s = std::bit_cast<qint64>(u << (64 - bits)) >> (64 - bits);
    if (t.startsWith("float")) {
        if (bits == 16)
            r.number = float(std::bit_cast<qfloat16>(quint16(u)));
        if (bits == 32)
            r.number = std::bit_cast<float>(quint32(u));
        if (bits == 64)
            r.number = std::bit_cast<double>(u);
    } else if (t.startsWith("q"))
        r.number = std::ldexp(double(s), 1 - bits);
    else if (t.startsWith("int")) {
        r.number = double(s);
        r.raw = QString::number(s);
    } else {
        r.number = double(u);
        r.raw = QString::number(u);
        if (t.startsWith("hex"))
            r.raw = "0x" + QString::number(u, 16).toUpper().rightJustified(bits / 4, '0');
        if (t.startsWith("bin"))
            r.raw = "0b" + QString::number(u, 2).rightJustified(bits, '0');
    }
    if (r.raw.isEmpty())
        r.raw = QString::number(r.number, 'g', 15);
    r.physical = r.number * p.factor + p.offset;
    if (!std::isfinite(r.physical))
        return r;
    r.valid = true;
    const QString key = t.startsWith("hex") || t.startsWith("bin") ? QString::number(u) : r.raw;
    if (p.labels.contains(key))
        r.display = p.labels[key].toVariant().toString();
    else {
        if (p.decimals < 0 && p.factor == 1 && p.offset == 0)
            r.display = r.raw;
        else
            r.display = p.decimals >= 0 ? QString::number(r.physical, 'f', p.decimals)
                                        : QString::number(r.physical, 'g', 13);
        if (!p.unit.isEmpty())
            r.display += " " + p.unit;
    }
    for (auto &rule : p.alarms)
        if (rule.triggered(r.number))
            r.alarm += (r.alarm.isEmpty() ? "" : " · ") +
                       (rule.message.isEmpty() ? rule.op + QString::number(rule.threshold) : rule.message);
    return r;
}

std::optional<Words> encode(QString type, QString text) {
    if (!types().contains(type))
        return {};
    int bits = width(type) * 16;
    quint64 u = 0;
    bool ok = false;
    text = text.trimmed();
    if (type.startsWith("float") || type.startsWith("q")) {
        double n = text.toDouble(&ok);
        if (!ok || !std::isfinite(n))
            return {};
        if (type.startsWith("q")) {
            if (n < -1 || n >= 1)
                return {};
            auto limit = qint64(1) << (bits - 1);
            u = quint64(qMin(limit - 1, qRound64(n * limit)));
        } else if (bits == 16) {
            if (!qIsFinite(float(qfloat16(n))))
                return {};
            u = std::bit_cast<quint16>(qfloat16(n));
        } else if (bits == 32) {
            if (!qIsFinite(float(n)))
                return {};
            u = std::bit_cast<quint32>(float(n));
        } else
            u = std::bit_cast<quint64>(n);
    } else if (type.startsWith("int")) {
        auto n = text.toLongLong(&ok);
        if (bits < 64 && (n < -(qint64(1) << (bits - 1)) || n >= (qint64(1) << (bits - 1))))
            return {};
        u = quint64(n);
    } else {
        int base = type.startsWith("hex") ? 16 : type.startsWith("bin") ? 2 : 10;
        if (base == 2 && text.startsWith("0b", Qt::CaseInsensitive))
            text.remove(0, 2);
        u = text.toULongLong(&ok, base);
        if (bits < 64 && u >= (quint64(1) << bits))
            return {};
    }
    if (!ok)
        return {};
    Words words;
    for (int i = 0; i < bits; i += 16)
        words.prepend(quint16(u >> i));
    order(type, words);
    return words;
}
} // namespace ps
