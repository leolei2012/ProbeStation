#pragma once
#include "domain.h"

namespace ps {
class History;
class Widgets;
// The project entry and layout index share a directory. HMI files live below it.
struct ProjectFiles {
    QString uuid;
    Device device;
    QJsonObject dashboard, qml, views;
    int page = 0;
    QByteArray entryHash, pointsHash, layoutHash;

    // Fully expanded view for session comparisons. Only the index is written to layout.json.
    QJsonObject layout() const;
    bool read(const QString &entry, QString &error);
    bool create(const QString &entry, QString &error, History *storage = nullptr, Widgets *widgets = nullptr);
    bool saveDevice(const QString &entry, QString &error);
    bool save(const QString &entry, bool layoutOnly, QString &error, Widgets *widgets = nullptr);
    static QByteArray digest(const QByteArray &bytes);

  private:
    using Files = QMap<QString, QByteArray>;
    bool stageDevice(const QString &entry, bool layoutOnly, Files &before, Files &after, QString &error) const;
    void rememberDevice(const QString &entry, const Files &files);
};
} // namespace ps
