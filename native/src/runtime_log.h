#pragma once
#include <QJsonObject>
#include <QString>

namespace ps {
// Installed once, after taking the application data directory lock.
class RuntimeLog final {
  public:
    explicit RuntimeLog(const QString &root);
    ~RuntimeLog();
    Q_DISABLE_COPY_MOVE(RuntimeLog)
    static void event(const QString &name, int device = 0, int page = -1);
    static QJsonObject summary(const QString &root, int limit);
    static QString folder(const QString &root);
};
} // namespace ps
