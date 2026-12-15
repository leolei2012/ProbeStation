#pragma once
#include "channel.h"

namespace ps {
class Window;
class Hmi final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap timers READ timers NOTIFY changed)
  public:
    explicit Hmi(Window *owner);
    QVariantMap timers() const;
    Q_INVOKABLE bool command(int position, const QString &action);
    void cancel(int device, bool writesOnly = false);
    void pruneTimers(int device, const QJsonObject &dashboard);

  signals:
    void changed();
    void notice(QString message);

  private:
    struct Job {
        int device = 0;
        QVariantMap tile;
        QPointer<Channel> channel;
        QJsonObject profile;
        qint64 deadline = 0, remaining = 0;
        QString state;
    };
    Window *w;
    QElapsedTimer elapsed;
    QTimer tick;
    QMap<QPair<int, QString>, Job> jobs;
    void refresh();
    void publish();
    void prune();
    QString send(const Job &job, bool validateOnly);
    bool report(const QString &message);
};
} // namespace ps
