#pragma once
#include "history.h"
namespace ps {
void exportPoints(const Device &d, QString path);
QList<Group> importPoints(QString path);
QList<Group> importMbp(QString path);
bool spreadsheetNumber(const QString &value);
void sampleBook(const QList<QStringList> &rows, const QString &path);
void historyBook(History &h, Range range, QString path);
} // namespace ps
