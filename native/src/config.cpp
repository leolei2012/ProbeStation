#include "config.h"
#include <QSqlError>
#include <QSqlQuery>
namespace ps {
Config::~Config() {
    if (!db.isValid())
        return;
    auto name = db.connectionName();
    db.close();
    db = {};
    QSqlDatabase::removeDatabase(name);
}
bool Config::open(const QString &file, QString &error) {
    error.clear();
    db = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
    db.setDatabaseName(file);
    if (!db.open()) {
        error = db.lastError().text();
        return false;
    }
    QSqlQuery q(db);
    if (!q.exec("CREATE TABLE IF NOT EXISTS profiles(id INTEGER PRIMARY KEY AUTOINCREMENT, config TEXT NOT "
                "NULL)")) {
        error = q.lastError().text();
        return false;
    }
    return true;
}
QList<Device> Config::devices(QString &error) const {
    QList<Device> out;
    QSqlQuery q(db);
    if (!q.exec("SELECT id,config FROM profiles ORDER BY id")) {
        error = q.lastError().text();
        return {};
    }
    while (q.next()) {
        auto d = Device::parse(QJsonDocument::fromJson(q.value(1).toByteArray()).object());
        d.id = q.value(0).toInt();
        error = d.validate();
        if (!error.isEmpty())
            return {};
        out << d;
    }
    return out;
}
bool Config::save(Device &d, QString &error) {
    error = d.validate();
    if (!error.isEmpty())
        return false;
    QSqlQuery q(db);
    q.prepare(d.id ? "UPDATE profiles SET config=? WHERE id=?" : "INSERT INTO profiles(config) VALUES(?)");
    q.addBindValue(QString::fromUtf8(QJsonDocument(d.json()).toJson(QJsonDocument::Compact)));
    if (d.id)
        q.addBindValue(d.id);
    if (!q.exec() || q.numRowsAffected() != 1) {
        error = "保存失败 " + q.lastError().text();
        return false;
    }
    if (!d.id)
        d.id = q.lastInsertId().toInt();
    return true;
}
bool Config::backup(const QString &path, QString &error) {
    QSqlQuery q(db);
    q.prepare("VACUUM INTO ?");
    q.addBindValue(path);
    if (q.exec())
        return true;
    error = q.lastError().text();
    return false;
}
bool Config::remove(int id, QString &error) {
    QSqlQuery q(db);
    q.prepare("DELETE FROM profiles WHERE id=?");
    q.addBindValue(id);
    if (q.exec() && q.numRowsAffected() == 1)
        return true;
    error = q.lastError().text();
    return false;
}
bool Config::importDevices(QList<Device> &list, QString &error) {
    auto copy = list;
    if (!db.transaction()) {
        error = db.lastError().text();
        return false;
    }
    for (auto &d : copy) {
        d.id = 0;
        if (!save(d, error)) {
            db.rollback();
            return false;
        }
    }
    if (!db.commit()) {
        error = db.lastError().text();
        db.rollback();
        return false;
    }
    list = copy;
    return true;
}

} // namespace ps
