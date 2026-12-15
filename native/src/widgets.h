#pragma once
#include <QObject>
#include <QSettings>
#include <QQmlEngine>
#include <QQuickItem>

class QWidget;
namespace ps {
// Single-file components share a rendering engine. Each instance has its own context and point.
class Widgets final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList names READ names NOTIFY changed)
  public:
    Widgets(QString root, QWidget *parent);
    QStringList names() const { return files.keys(); }
    void setProject(const QString &entry);
    bool isTrusted(const QString &name) const;
    bool copyUsed(const QJsonArray &pages, const QString &folder, QString &error) const;
    bool saveUsed(const QVariantList &pages, QString &error);
    Q_INVOKABLE void scan();
    Q_INVOKABLE QString importFile();
    Q_INVOKABLE void browse();
    Q_INVOKABLE bool trust(const QString &name);
    Q_INVOKABLE QString mount(QQuickItem *host, const QString &name, QObject *data);
    Q_INVOKABLE void clear(QQuickItem *host);

  signals:
    void changed();

  private:
    QWidget *window;
    QString location, personal, project;
    QSettings preferences;
    QQmlEngine engine;
    QMap<QString, QString> files;
    bool trusted(const QString &name, const QByteArray &source) const;
    bool approve(const QString &path, const QByteArray &source);
};
} // namespace ps
