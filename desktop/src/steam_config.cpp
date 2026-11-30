#include "steam_config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>

namespace {
QByteArray read(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(1024 * 1024) : QByteArray();
}

const QRegularExpression tokenRe(R"re("token"\s+"([A-Za-z0-9]{16,64})")re");
const QRegularExpression uriRe(R"re(("uri"\s+")[^"\r\n]+("))re");
const QRegularExpression dataRe(R"re(("data"\s*\{)([^{}]*)(\}))re");
const QRegularExpression eventsRe(R"re("events"\s+"([^"\r\n]*)")re");

}

SteamConfig SteamConfig::locate()
{
    QSettings registry("HKEY_CURRENT_USER\\Software\\Valve\\Steam", QSettings::NativeFormat);
    const QString root = registry.value("SteamPath").toString();
    if (root.isEmpty()) return {};
    QStringList libraries{root};
    const QRegularExpression paths(R"re("path"\s+"([^"]+)")re");
    const auto folders = QString::fromUtf8(read(QDir(root).filePath("steamapps/libraryfolders.vdf")));
    auto matches = paths.globalMatch(folders);
    while (matches.hasNext()) {
        const QString path = matches.next().captured(1).replace("\\\\", "\\");
        const auto normalized = QDir::fromNativeSeparators(path);
        if (!libraries.contains(normalized)) libraries.append(normalized);
    }
    const QRegularExpression installDir(R"re("installdir"\s+"([^"/\\]+)")re");
    for (const auto &path : libraries) {
        const auto apps = QDir(path).filePath("steamapps");
        const auto manifest = installDir.match(QString::fromUtf8(read(QDir(apps).filePath("appmanifest_570.acf"))));
        const QString folder = QDir(apps).filePath("common/" + manifest.captured(1) + "/game/dota/cfg");
        if (!manifest.hasMatch() || !QFileInfo(folder).isDir()) continue;
        const QDir integration(QDir(folder).filePath("gamestate_integration"));
        SteamConfig config{integration.filePath("gamestate_integration_ancient_pulse.cfg"), {}, {}};
        config.token = tokenRe.match(QString::fromUtf8(read(config.path))).captured(1).toLatin1();
        const auto previous = read(integration.filePath("gamestate_integration_gsistat_tracker.cfg"));
        if (previous.startsWith("\"GSIstat Tracker\"")) {
            config.previousDeviceToken = tokenRe.match(QString::fromUtf8(previous)).captured(1).toLatin1();
        }
        return config;
    }
    return {};
}

bool SteamConfig::isValidToken(const QByteArray &key)
{
    static const QRegularExpression validToken(QStringLiteral("\\A[A-Za-z0-9]{16,64}\\z"));
    return validToken.match(QString::fromLatin1(key)).hasMatch();
}

bool SteamConfig::install(const QByteArray &key, bool *changed, QString *error)
{
    *changed = false;
    if (path.isEmpty()) {
        *error = QObject::tr("Could not find the Dota 2 Steam installation.");
        return false;
    }
    if (!isValidToken(key)) {
        *error = QObject::tr("The local GSI token is invalid.");
        return false;
    }
    const auto original = read(path);
    QString text = QString::fromUtf8(original.isEmpty() ?
        read(":/config/gamestate_integration_ancient_pulse.cfg") : original);
    if (!uriRe.match(text).hasMatch()) {
        *error = QObject::tr("The GSI template is missing a destination URI.");
        return false;
    }
    text.replace(uriRe, QStringLiteral("\\1http://127.0.0.1:8080/gsi\\2"));
    text.replace("REPLACE_WITH_YOUR_GSI_TOKEN", QString::fromLatin1(key));
    const auto old = tokenRe.match(text);
    if (!old.hasMatch()) {
        *error = QObject::tr("The installed GSI config has an unexpected format.");
        return false;
    }
    text.replace(old.capturedStart(1), old.capturedLength(1), QString::fromLatin1(key));
    const auto data = dataRe.match(text);
    if (data.hasMatch()) {
        auto fields = data.captured(2);
        const auto enabled = eventsRe.match(fields);
        if (enabled.hasMatch()) {
            fields.replace(enabled.capturedStart(1), enabled.capturedLength(1), QStringLiteral("1"));
        } else {
            const auto newline = text.contains("\r\n") ? QStringLiteral("\r\n") : QStringLiteral("\n");
            fields.prepend(newline + QStringLiteral("        \"events\"    \"1\"") + newline);
        }
        text.replace(data.capturedStart(2), data.capturedLength(2), fields);
    }
    const QByteArray next = text.toUtf8();
    if (next == original) {
        token = key;
        return true;
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        *error = QObject::tr("Could not create the GSI folder.");
        return false;
    }
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(next) != next.size() || !output.commit()) {
        *error = QObject::tr("Could not update the Dota 2 config: %1").arg(output.errorString());
        return false;
    }
    token = key;
    *changed = true;
    return true;
}
