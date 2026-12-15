#pragma once
#include "projectfiles.h"

// Copy the portable point table and UI files, never a live database or local settings.
inline bool copyProjectAssets(const QDir &source, const QDir &target) {
    if (!QFile::copy(source.filePath("points.json"), target.filePath("points.json")))
        return false;
    for (const auto &path : {"HMI", "HMI/qml", "HMI/widgets"}) {
        const QDir directory(source.filePath(path));
        if (!directory.exists())
            continue;
        if (!target.mkpath(path))
            return false;
        for (const auto &file : directory.entryInfoList({"*.json", "*.qml"}, QDir::Files | QDir::NoSymLinks))
            if (!QFile::copy(file.filePath(), target.filePath(path + QString("/") + file.fileName())))
                return false;
    }
    return true;
}

inline ps::ProjectFiles readState(const QString &entry) {
    QString error;
    ps::ProjectFiles state;
    if (!state.read(entry, error)) {
        qWarning() << error;
        return {};
    }
    return state;
}
