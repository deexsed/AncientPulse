#pragma once

#include <QByteArray>
#include <QString>

struct SteamConfig
{
    QString path;
    QByteArray token;
    QByteArray previousDeviceToken;

    static SteamConfig locate();
    static bool removeInstalled();
    static bool isValidToken(const QByteArray &key);
    bool install(const QByteArray &key, bool *changed, QString *error);
};
