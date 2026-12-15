#pragma once
#include "projectfiles.h"

namespace ps {
class Window;
class Projects : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path NOTIFY changed)
    Q_PROPERTY(QStringList recent READ recent NOTIFY changed)
    Q_PROPERTY(bool modified READ modified NOTIFY changed)
  public:
    Projects(Window *window, const QString &root);
    int restore(const QList<Device> &devices);
    void attach();
    bool check();
    void reloadPanel();
    int pageFor(int id) const;
    QJsonObject viewsFor(int id) const;
    void updateView(const QString &section, const QJsonObject &view);
    void bindPlot(class Plot *plot, const QString &section);
    bool isOpen(int id) const;
    bool prepareExit();
    bool saveProfile(int id);
    bool saveDesign(int id, const QJsonObject &dashboard, const QJsonObject &qml, class Board &board,
                    class Panels &panels, Widgets &widgets, QString &error);
    QString path() const;
    QString fileFor(int id) const;
    QStringList recent() const;
    bool modified() const;
    void create(Device profile, bool configure);
    Q_INVOKABLE bool expanded(int id) const;
    Q_INVOKABLE void setExpanded(int id, bool expanded);
    Q_INVOKABLE void open();
    Q_INVOKABLE bool openFile(QString path);
    Q_INVOKABLE bool save(bool saveAs);
    Q_INVOKABLE void closeCurrent();
    bool saveFile(QString file);
    QString error() const { return lastError; }
  signals:
    void changed();

  private:
    Window *w;
    QSettings store;
    QTimer layoutTimer;
    QString lastError;
    QHash<int, bool> dirty;
    bool loading = false;
    QString prefix(int id) const;
    QString chooseEntry(const QString &name, bool saveAs);
    bool bindDatabase(int id, const QString &file, const QString &uuid, QString &error);
    void remember(const QString &file, const ProjectFiles &files);
    void cacheViews(int id, const QJsonObject &views);
    bool fail(QString message);
    bool recordSave(int id, const ProjectFiles &state, const QString &error);
    ProjectFiles snapshot() const;
};
} // namespace ps
