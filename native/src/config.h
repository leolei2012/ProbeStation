#pragma once
#include "domain.h"
#include <QSqlDatabase>
namespace ps {
class Config {
    QSqlDatabase db;

  public:
    Config() = default;
    Q_DISABLE_COPY(Config)
    ~Config();
    bool open(const QString &file, QString &error);
    QList<Device> devices(QString &error) const;
    bool save(Device &device, QString &error);
    bool backup(const QString &path, QString &error);
    bool remove(int id, QString &error);
    bool importDevices(QList<Device> &devices, QString &error);
};
} // namespace ps
