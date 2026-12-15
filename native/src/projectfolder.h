#pragma once
#include <QString>

class QWidget;
namespace ps {
QString projectFolderError(const QString &name);
// Returns the proposed new directory, without creating it. An empty result means cancel.
QString chooseProjectFolder(QWidget *parent, const QString &suggestedName, const QString &baseDir,
                            bool saveAs);
} // namespace ps
