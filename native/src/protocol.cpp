#include "protocol.h"
namespace ps::mb {
static int byte(QByteArrayView b, int i) {
    return quint8(b.at(i));
}
static int word(QByteArrayView b, int i) {
    return byte(b, i) * 256 + byte(b, i + 1);
}
static void put(QByteArray &b, int n) {
    b += char(n >> 8);
    b += char(n);
}
quint16 crc(QByteArrayView bytes) {
    quint16 n = 0xffff;
    for (quint8 value : bytes) {
        n ^= value;
        for (int i = 0; i < 8; ++i)
            n = (n >> 1) ^ ((n & 1) ? 0xa001 : 0);
    }
    return n;
}
QByteArray pack(const Frame &f, bool rtu) {
    QByteArray b;
    if (!rtu) {
        put(b, f.tx);
        put(b, 0);
        put(b, f.pdu.size() + 1);
    }
    b += char(f.unit);
    b += f.pdu;
    if (rtu) {
        auto c = crc(b);
        b += char(c);
        b += char(c >> 8);
    }
    return b;
}
Result take(QByteArray &b, bool rtu, bool request, Frame &f) {
    if (b.size() < (rtu ? 3 : 7))
        return Result::Partial;
    int n;
    if (!rtu) {
        n = word(b, 4) + 6;
        if (word(b, 2) != 0 || n < 8 || n > 260)
            return Result::Bad;
    } else {
        int fc = byte(b, 1);
        if (request && (fc == 15 || fc == 16)) {
            if (b.size() < 7)
                return Result::Partial;
            n = 9 + byte(b, 6);
        } else if (request)
            n = 8;
        else if (fc & 128)
            n = 5;
        else
            n = (fc >= 1 && fc <= 4) ? 5 + byte(b, 2) : 8;
        if (n > 256)
            return Result::Bad;
    }
    if (b.size() < n)
        return Result::Partial;
    if (rtu && crc(QByteArrayView(b).first(n)) != 0)
        return Result::Bad;
    f.tx = rtu ? 0 : word(b, 0);
    f.unit = byte(b, rtu ? 0 : 6);
    f.pdu = b.mid(rtu ? 1 : 7, n - (rtu ? 3 : 7));
    b.remove(0, n);
    return Result::Ok;
}
QByteArray read(int fc, int addr, int quantity) {
    QByteArray b(1, char(fc));
    put(b, addr);
    put(b, quantity);
    return b;
}
static QByteArray bytes(const Words &values, bool bits) {
    QByteArray b;
    if (bits) {
        b.resize((values.size() + 7) / 8, 0);
        for (int i = 0; i < values.size(); ++i)
            if (values[i])
                b[i / 8] |= char(1 << (i % 8));
    } else
        for (auto n : values)
            put(b, n);
    return b;
}
static Words extract(QByteArrayView b, int n, bool bits) {
    Words w;
    for (int i = 0; i < n; ++i)
        w << (bits ? (byte(b, i / 8) >> (i % 8)) & 1 : word(b, i * 2));
    return w;
}
QByteArray write(int fc, int addr, const Words &data, bool multiple) {
    if ((fc != 1 && fc != 3) || addr < 0 || addr > 65535 || data.isEmpty() ||
        data.size() > (fc == 1 ? 1968 : 123) || data.size() + addr > 65536 ||
        (fc == 1 && std::any_of(data.begin(), data.end(), [](auto n) { return n > 1; })))
        return {};
    if (data.size() == 1 && !multiple)
        return read(fc == 1 ? 5 : 6, addr, fc == 1 ? (data[0] ? 0xff00 : 0) : data[0]);
    auto b = read(fc == 1 ? 15 : 16, addr, data.size());
    auto values = bytes(data, fc == 1);
    b += char(values.size());
    return b + values;
}
QString check(QByteArrayView request, QByteArrayView response, Words &out) {
    if (request.size() < 5 || response.size() < 2)
        return "报文长度不足";
    int fc = byte(request, 0);
    if (byte(response, 0) == (fc | 128))
        return "Modbus 异常码 " + QString::number(byte(response, 1));
    if (byte(response, 0) != fc)
        return "功能码不匹配";
    if (fc > 4)
        return response == request.first(5) ? QString() : "写入回执不匹配";
    int n = word(request, 3), len = fc <= 2 ? (n + 7) / 8 : n * 2;
    if (byte(response, 1) != len || response.size() != len + 2)
        return "响应长度不匹配";
    out = extract(response.sliced(2), n, fc <= 2);
    return {};
}
Memory::Memory(const Device &d) {
    for (auto &g : d.groups)
        if (g.enabled)
            for (int i = 0; i < g.count; i++)
                data.insert((g.fc << 16) + g.start + i, 0);
}
Words Memory::values(int fc, int a, int n) const {
    Words w;
    if (a < 0 || a > 65535 || n <= 0 || n > 65536 - a)
        return {};
    for (int i = 0; i < n; ++i) {
        int k = (fc << 16) + a + i;
        if (!data.contains(k))
            return {};
        w << data.value(k);
    }
    return w;
}
bool Memory::update(int fc, int a, const Words &w) {
    if (w.isEmpty() || values(fc, a, w.size()).isEmpty())
        return false;
    for (int i = 0; i < w.size(); ++i)
        data[(fc << 16) + a + i] = w[i];
    return true;
}
QByteArray Memory::answer(QByteArrayView r) {
    if (r.isEmpty())
        return {};
    const int fc = byte(r, 0);
    auto fail = [fc](int code) {
        QByteArray b(1, char(fc | 128));
        b += char(code);
        return b;
    };
    if (r.size() < 5)
        return fail(3);
    int a = word(r, 1), n = word(r, 3);
    if (fc >= 1 && fc <= 4) {
        if (r.size() != 5 || n < 1 || n > (fc <= 2 ? 2000 : 125))
            return fail(3);
        auto v = values(fc, a, n);
        if (v.isEmpty())
            return fail(2);
        auto raw = bytes(v, fc <= 2);
        QByteArray b(1, char(fc));
        b += char(raw.size());
        return b + raw;
    }
    Words v;
    if (fc == 5 || fc == 6) {
        if (r.size() != 5 || (fc == 5 && n != 0xff00 && n != 0))
            return fail(3);
        v << quint16(fc == 5 ? (n > 0) : n);
    } else if (fc == 15 || fc == 16) {
        if (r.size() < 6 || n < 1 || n > (fc == 15 ? 1968 : 123) ||
            byte(r, 5) != (fc == 15 ? (n + 7) / 8 : n * 2) || r.size() != 6 + byte(r, 5))
            return fail(3);
        v = extract(r.sliced(6), n, fc == 15);
    } else
        return fail(1);
    return update(fc == 5 || fc == 15 ? 1 : 3, a, v) ? r.first(5).toByteArray() : fail(2);
}
} // namespace ps::mb
