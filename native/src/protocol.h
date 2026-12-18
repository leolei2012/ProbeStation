#pragma once
#include "domain.h"
namespace ps::mb {
constexpr int maxReadQuantity(int fc) { return fc <= 2 ? 2000 : 125; }
quint16 crc(QByteArrayView bytes);
struct Frame {
    int tx = 0, unit = 0;
    QByteArray pdu;
};
QByteArray pack(const Frame &f, bool rtu);
enum class Result { Partial, Bad, Ok };
Result take(QByteArray &buffer, bool rtu, bool request, Frame &f);
QByteArray read(int fc, int addr, int quantity);
QByteArray write(int fc, int addr, const Words &data, bool multiple);
QString check(QByteArrayView request, QByteArrayView response, Words &out);
class Memory {
    QHash<int, quint16> data;

  public:
    explicit Memory(const Device &d);
    bool update(int fc, int addr, const Words &words);
    Words values(int fc, int addr, int count) const;
    QByteArray answer(QByteArrayView request);
};
} // namespace ps::mb
