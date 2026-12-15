#pragma once
#include "domain.h"
namespace ps::iap {
quint32 checksum(QByteArrayView data);
using Exchange = std::function<QByteArray(const QByteArray &, int)>;
void transfer(const QByteArray &image, int chunk, const Exchange &exchange, std::atomic_bool &cancel,
              std::function<void(int)> progress);
void flash(const Device &device, int station, const QByteArray &image, int chunk, std::atomic_bool &cancel,
           std::function<void(int)> progress);
} // namespace ps::iap
