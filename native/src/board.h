#pragma once
#include "domain.h"
#include <QSqlDatabase>

namespace ps {
class Widgets;
// Layouts contain plain data and refer to QML components by filename.
class Board final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList names READ names NOTIFY layoutChanged)
    Q_PROPERTY(int current READ current NOTIFY layoutChanged)
    Q_PROPERTY(QString title READ title NOTIFY layoutChanged)
    Q_PROPERTY(bool editing READ editing NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList tiles READ tiles NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList points READ points NOTIFY deviceChanged)
    Q_PROPERTY(QVariantMap values READ values NOTIFY valuesChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
  public:
    explicit Board(QString root, QObject *parent = nullptr, Widgets *library = nullptr);
    Widgets *widgets() const { return library; }
    ~Board() override;
    void setDevice(const Device &d);
    QJsonObject projectData() const;
    bool setProjectData(const QJsonObject &data);
    // An in-memory design surface. It never opens the layout database or arms controls.
    bool previewLayout(const Device &device, const QJsonArray &tiles);
    static bool validateProject(const Device &device, const QJsonObject &data, QString &error);
    void refresh(const QHash<QString, Reading> &latest, bool online, const QSet<int> &paused);
    QStringList names() const;
    int current() const { return page; }
    QString title() const;
    bool editing() const { return !draft.isEmpty(); }
    QVariantList tiles() const;
    QVariantList points() const { return bindings; }
    QVariantMap values() const { return snapshot; }
    QString error() const { return problem; }

    Q_INVOKABLE QString presetError(QString key, QString value) const;
    Q_INVOKABLE void previewPoint(const QString &key, bool trend);
    Q_INVOKABLE bool select(int index);
    Q_INVOKABLE void edit(bool create = false);
    Q_INVOKABLE void cancelEdit();
    Q_INVOKABLE void setDraftName(const QString &name) {
        if (editing())
            draft["name"] = name;
    }
    Q_INVOKABLE bool save(QString name);
    Q_INVOKABLE bool erase();
    Q_INVOKABLE void reset();
    Q_INVOKABLE bool put(int index, QVariantMap item);
    Q_INVOKABLE void remove(int index);
    Q_INVOKABLE void move(int from, int to);
    Q_INVOKABLE void resize(int index, int span);
    Q_INVOKABLE void importLayout();
    Q_INVOKABLE void exportLayout();
    Q_INVOKABLE void clearError();

    bool loadFile(const QString &path);
    bool saveFile(const QString &path);

  signals:
    void layoutChanged();
    void deviceChanged();
    void valuesChanged();
    void previewChanged();
    void errorChanged();

  private:
    Widgets *library;
    QString previewKey;
    bool previewTrend = false;
    QSqlDatabase db;
    QString root, problem;
    int deviceId = 0, page = 0;
    bool loaded = false;
    QVariantList pages, bindings;
    QVariantMap draft, snapshot;
    QHash<QString, QVariantMap> byKey;
    QHash<QString, QVariantList> traces;
    QHash<QString, qint64> lastSample;
    bool open();
    QVariantList defaults() const;
    bool fail(const QString &message);
    bool persist(QVariantList layouts, int index);
    void bind(const Device &d);
    bool normalize(QVariantMap &item, bool allowDetached = false);
    bool decodeProject(const QJsonObject &data, QVariantList &layouts, int &index);
    QString uniqueName(const QString &base) const;
};
} // namespace ps
