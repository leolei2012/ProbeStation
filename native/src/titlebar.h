#pragma once
#include <QWidget>
class QMenuBar;
class QAbstractButton;
class QDockWidget;
namespace ps {
QDockWidget *createPanelDock(QWidget *owner, const QString &title, const QString &name,
                             QWidget *tools = nullptr);

class TitleBar final : public QWidget {
  public:
    explicit TitleBar(QWidget *owner);
    QMenuBar *menus;

  private:
    bool eventFilter(QObject *, QEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void toggleSize();
    void updateSizeButton();
    QAbstractButton *sizeButton;
};
} // namespace ps
