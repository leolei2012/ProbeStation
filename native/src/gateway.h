#pragma once
#include "operations.h"
class QHttpServerRequest;
class QHttpServer;
class QWebSocket;
namespace ps {
class Gateway : public QObject {
    QHttpServer *api = nullptr, *mcp = nullptr;
    QList<QWebSocket *> sockets;
    Call call;
    bool active = false, writable = false;
    bool accepts(const QHttpServerRequest &request) const;

  public:
    Gateway(QObject *parent, Call call);
    bool start(bool lan, int restPort, int mcpPort, bool allowWrite, QString &error);
    void stop();
    void publish(QJsonObject update);
    int port(bool tools) const;
};
} // namespace ps
