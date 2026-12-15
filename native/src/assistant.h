#pragma once
#include <QWidget>
#include "operations.h"
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QPointer>
#include <functional>
class QPlainTextEdit;
class QPushButton;
class QLabel;
class QCheckBox;
namespace ps {
class Assistant : public QWidget {
    QString ini, url, model;
    QJsonObject profile;
    QHash<QString, QString> keys;
    QString preview, lastError;
    QJsonArray conversation;
    QNetworkAccessManager http;
    QPointer<QNetworkReply> active;
    QPlainTextEdit *messages, *input;
    QPushButton *settings, *send, *clear;
    QLabel *status;
    void submit();
    bool running = false, compact = false;
    int generation = 0;
    QCheckBox *tools, *remember;
    void saveChat();
    QPushButton *attach;
    QJsonArray images;
    QString staged;
    void activate(QJsonObject selected);
    void resetChat();
    void stop();
    QNetworkReply *complete(QJsonObject config, QJsonArray rows, QJsonArray functions,
                            std::function<void(QJsonObject, QString)> done,
                            std::function<void(QString)> progress = {});
    void request(QJsonArray next, int serial);
    void execute(QJsonArray next, QJsonArray calls, int serial);
    void finish(QString message);

  public:
    Call invoke;
    bool canConfigure() const { return !running; }
    void configure();
    void ask(QString prompt, Reply reply);
    void service(QString action, QJsonObject args, Reply done);
    Assistant(QString path, std::function<QString()> context, QWidget *parent = nullptr);
};
} // namespace ps
