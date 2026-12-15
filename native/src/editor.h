#pragma once
#include "domain.h"
#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace ps {
enum class DeviceForm { NewProject, Communication, RunningCommunication };
bool editDevice(QWidget *parent, Device &d, DeviceForm mode = DeviceForm::NewProject);
bool editPoints(QWidget *parent, Device &d, const QString &initialPoint);
bool editGroup(QWidget *parent, Group &g, bool slave, bool step);
bool editPoint(QWidget *parent, Point &p, Group &group, const QString &caption);
class WriteDialog final : public QDialog {
    Q_OBJECT
    QLineEdit *value;
    QComboBox *mode;
    QCheckBox *autoClose;
    QPushButton *write;
    QLabel *status;
    bool canChooseMode;

  public:
    WriteDialog(QWidget *parent, const Device &d, const Group &g, const Point &p, bool closeOnSuccess);
    void writeFinished(const QString &message, bool ok);

  signals:
    void writeRequested(const Words &words, bool multiple);
    void closeOnSuccessChanged(bool enabled);
};
} // namespace ps
