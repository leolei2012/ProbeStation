#pragma once
#include <QtCore>

namespace ps {
// Names in the index are relative to the project. A QML path is relative to its own page JSON.
class ProjectHmi {
  public:
    using Files = QMap<QString, QByteArray>;
    explicit ProjectHmi(const QDir &directory) : root(directory) {}
    bool read(QJsonObject &index, QString &error);
    bool encode(QJsonObject &index, const ProjectHmi &previous, QString &error);
    bool readSource(int selected, const QJsonObject &before, const QByteArray &expected, QJsonObject &after,
                    QByteArray &newHash, QString &error);
    QByteArray fingerprint(const QByteArray &manifest) const;
    Files files;

  private:
    struct Page {
        QString type, name, json, qml;
        QJsonObject data;
    };
    QDir root;
    QList<Page> pages;
    QSet<QString> used;

    bool readPage(const QString &path, const QString &type, QJsonObject &page, QString &error);
    QString writePage(const QJsonObject &page, const QString &type, const ProjectHmi &previous);
    QString allocate(QString name, const QString &prefix, const QString &extension);
};
} // namespace ps
