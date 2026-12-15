#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QMap>
#include <QNetworkRequest>

namespace ps::provider {
// Public configurations never contain credentials. The caller supplies a key only
// for constructing a request for its validated, saved endpoint.
QJsonArray catalog();
QJsonObject lookup(const QString &provider, const QString &model);
QStringList protocols();
QStringList efforts();
QString validate(QJsonObject &profile);
struct Packet {
    QNetworkRequest request;
    QJsonObject body;
};
Packet encode(const QJsonObject &profile, const QString &key, const QJsonArray &messages,
              const QJsonArray &tools);

// One decoder per HTTP response. Tool calls are published only at a verified
// end of response, after reconstructing every streamed argument fragment.
class Decoder {
  public:
    explicit Decoder(QString protocol) : protocol(protocol) {}
    void feed(QByteArray chunk);
    QJsonObject finish();
    QString text, error;

  private:
    QString protocol, reasoning;
    QByteArray buffer, event;
    bool sse = false, ended = false;
    QMap<int, QJsonObject> parts, calls;
    QMap<int, QString> arguments;
    void line(QByteArray data);
    void consume(const QJsonObject &obj);
    void tool(int index, QString id, QString name, QJsonValue args);
};
} // namespace ps::provider
