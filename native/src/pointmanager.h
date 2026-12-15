#pragma once
#include "domain.h"
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTableWidget;

namespace ps {
// Changes stay in this copy until the enclosing device editor is accepted.
class PointManager final : public QWidget {
  public:
    explicit PointManager(const Device &device, const QString &initialKey, QWidget *parent);
    const QList<Group> &groups() const { return draft; }
    void setBus(bool isSlave, int unit, bool step);

  private:
    enum class Position { Append, Before, After, Current };
    QList<Group> draft;
    bool slave, stepped;
    int slaveId;
    int matches = 0;
    QListWidget *list;
    QTableWidget *table;
    QStackedWidget *stack;
    QLineEdit *search;
    QLabel *title, *detail, *summary, *empty;
    QPushButton *editSection, *removeSection, *add, *before, *after, *edit, *remove;
    bool eventFilter(QObject *object, QEvent *event) override;
    int selectedRow() const;
    void refreshGroups(int group, int row = 0);
    void showGroup(int row);
    void updateHeader();
    void filter(int prefer);
    void updateActions();
    void changeGroup(bool create);
    void deleteGroup();
    void changePoint(Position position);
    void deletePoint();
    void contextMenu(const QPoint &pos);
};
} // namespace ps
