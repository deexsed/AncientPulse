#pragma once

#include <QByteArray>
#include <QString>

struct SteamConfig
{
    QString path;
    QByteArray token;

    static SteamConfig locate();
    bool install(const QByteArray &key, bool *changed, QString *error);
};
