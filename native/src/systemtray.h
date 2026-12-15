#pragma once
#include <QObject>
#include <QPointer>
#include <QSettings>

class QActionGroup;
class QDockWidget;
class QMainWindow;
class QMenu;
class QSystemTrayIcon;

namespace ps {
class SystemTray final : public QObject {
  public:
    SystemTray(QMainWindow *window, const QString &root, QMenu *settings);
    bool shouldExit();
    void quit();
    bool inBackground() const;
    void alert(const QString &message, bool warning);

  private:
    QMainWindow *window;
    QSettings preferences;
    QSystemTrayIcon *icon;
    QActionGroup *choices;
    QList<QPointer<QDockWidget>> floating;
    bool exiting = false;
    bool quitOnLastWindow = true;
    void select(const QString &mode);
    QString ask(bool available);
    void restore();
};
} // namespace ps
