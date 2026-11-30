#pragma once

#include <QDir>
#include <QSettings>
#include <QStandardPaths>

inline QSettings profileSettings()
{
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return QSettings(QDir(directory).filePath("settings.ini"), QSettings::IniFormat);
}
