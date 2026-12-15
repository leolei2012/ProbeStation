#pragma once
#include "domain.h"

namespace ps {
// Syntax and literal point references only. This must not load modules or evaluate JavaScript.
QJsonArray checkHmiSource(const QString &source, const Device &device, QStringList &warnings);
} // namespace ps
