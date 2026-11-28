#include "tracker_session.h"

#include <QCoreApplication>
#include <QDir>
#include <QLocale>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrl>
#include <QtMath>
#include <utility>

namespace {
QString words(QString name)
{
    for (const auto &prefix : {QString("npc_dota_hero_"), QString("item_")}) {
        if (name.startsWith(prefix)) name.remove(0, prefix.size());
    }
    name.replace('_', ' ');
    if (!name.isEmpty()) name[0] = name[0].toUpper();
    return name;
}

QString number(const QJsonObject &object, const QString &key)
{
    const auto value = object.value(key);
    return value.isDouble() ? QLocale().toString(value.toInt()) : QStringLiteral("—");
}

QString timeText(int clock)
{
    if (clock < -86400 || clock > 86400) return QStringLiteral("—");
    const int s = qAbs(clock);
    return QStringLiteral("%1%2:%3").arg(clock < 0 ? "−" : "").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
}

QString seconds(const QJsonObject &object, const QString &key)
{
    const double n = object.value(key).toDouble(-1);
    return n >= 0 && n <= 86400 ? QString::number(qCeil(n)) + QStringLiteral(" с") : QStringLiteral("—");
}

QVariantList rows(const QJsonObject &values, bool abilities)
{
    QVariantList result;
    for (auto it = values.begin(); it != values.end(); ++it) {
        const auto value = it.value().toObject();
        const auto name = value.value("name").toString();
        if (name.isEmpty() || name == "empty" || name == "item_empty") continue;
        QString section;
        if (!abilities) {
            if (it.key().startsWith("stash")) section = QObject::tr("Тайник");
            else if (it.key().startsWith("neutral")) section = QObject::tr("Нейтральный");
            else if (it.key().startsWith("teleport")) section = QObject::tr("Телепорт");
            else if (it.key().startsWith("slot")) {
                section = it.key().sliced(4).toInt() >= 6 ? QObject::tr("Рюкзак") : QObject::tr("Инвентарь");
            }
        }
        const QString details = abilities ? QObject::tr("Ур. %1").arg(number(value, "level")) :
            value.value("item_charges").isDouble() ? QObject::tr("%1 · заряды %2").arg(section, number(value, "item_charges")) : section;
        result.append(QVariantMap{{"name", words(name)}, {"details", details}, {"cooldown", seconds(value, "cooldown")}});
    }
    return result;
}

QSettings startRegistry()
{
    return QSettings("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", QSettings::NativeFormat);
}
}

TrackerSession::TrackerSession(const QString &directory)
    : history_(QDir(directory).filePath("matches.sqlite")), steam_(SteamConfig::locate())
{
    clock_.start();
    autostart_ = startRegistry().contains("GSIstatTracker");
    listening_ = ingress_.listen();
    connect(&device_, &DeviceLink::claimed, this, &TrackerSession::installConfig);
    connect(&device_, &DeviceLink::changed, this, &TrackerSession::refreshStatus);
    connect(&device_, &DeviceLink::settingsLoaded, this, [this](const QJsonObject &settings) {
        if (settings.isEmpty()) {
            setOperation(false, tr("ESP32 вернула пустые настройки"));
            return;
        }
        preferences_ = settings.toVariantMap();
        emit preferencesChanged();
        setOperation(true, tr("Настройки считаны с ESP32"));
    });
    connect(&device_, &DeviceLink::operationFinished, this, [this](bool ok, const QString &message) {
        const auto provisioned = std::exchange(recoveryToken_, {});
        if (ok && !provisioned.isEmpty()) installConfig(provisioned);
        progress_ = -1;
        setOperation(ok, message);
    });
    connect(&device_, &DeviceLink::uploadProgress, this, [this](int percent) {
        progress_ = percent;
        refreshStatus();
    });
    connect(&ingress_, &GsiServer::snapshotReceived, this, &TrackerSession::acceptSnapshot);
    if (!steam_.token.isEmpty() && listening_) installConfig(steam_.token);
    else configStatus_ = steam_.path.isEmpty() ? tr("Dota 2 не найдена в Steam") : tr("Подключите ESP32 по USB для привязки");
    refreshStatus();
    refreshHistory();
}

void TrackerSession::installConfig(const QByteArray &token)
{
    device_.setToken(token);
    ingress_.setToken(token);
    if (!listening_) return;
    bool changed = false;
    QString error;
    if (steam_.install(token, &changed, &error)) {
        configStatus_ = changed ? tr("GSI настроен. Перезапустите Dota 2, если она открыта.") : tr("Конфиг GSI установлен");
    } else configStatus_ = error;
    refreshStatus();
}

void TrackerSession::refreshStatus()
{
    const qint64 gsiAge = lastPacket_ < 0 ? -1 : (clock_.elapsed() - lastPacket_) / 1000;
    const auto delivered = device_.lastDeliveredAge();
    const QVariantMap next{{"connection", device_.status()}, {"address", device_.address()},
        {"gsiAge", gsiAge}, {"deliveredAge", delivered}, {"channel", device_.lastChannel()},
        {"listening", listening_}, {"config", configStatus_}, {"operation", operation_},
        {"operationOk", operationOk_}, {"progress", progress_}, {"database", history_.isOpen()},
        {"autostart", autostart_}};
    if (gsiAge >= 8 && !match_.isEmpty()) {
        match_.clear();
        emit matchChanged();
    }
    if (next != status_) {
        status_ = next;
        emit statusChanged();
    }
}

void TrackerSession::acceptSnapshot(const QJsonObject &snapshot, const QByteArray &packet)
{
    lastPacket_ = clock_.elapsed();
    device_.submit(packet);
    history_.accept(snapshot, lastPacket_ + 1);
    configStatus_ = tr("Конфиг GSI активен");
    const auto map = snapshot.value("map").toObject();
    const auto player = snapshot.value("player").toObject();
    const auto hero = snapshot.value("hero").toObject();
    const auto phase = map.value("game_state").toString();
    const bool play = phase.endsWith("GAME_IN_PROGRESS") || phase.endsWith("PRE_GAME") ||
        phase.endsWith("POST_GAME");
    QVariantMap next;
    if (play && player.value("activity").toString() != "spectating" && !hero.value("name").toString().isEmpty()) {
        const auto kda = QStringLiteral("%1 / %2 / %3").arg(number(player, "kills"), number(player, "deaths"), number(player, "assists"));
        const auto buyback = hero.value("buyback_cooldown").toInt(-1);
        next = {{"hero", words(hero.value("name").toString())}, {"level", number(hero, "level")},
            {"time", timeText(map.value("clock_time").toInt(-86401))}, {"paused", map.value("paused").toBool()},
            {"score", number(map, "radiant_score") + " : " + number(map, "dire_score")},
            {"hp", number(hero, "health") + " / " + number(hero, "max_health")},
            {"mp", number(hero, "mana") + " / " + number(hero, "max_mana")}, {"kda", kda},
            {"gold", number(player, "gold")}, {"net", number(player, "net_worth")},
            {"gpm", number(player, "gpm")}, {"xpm", number(player, "xpm")},
            {"buyback", number(hero, "buyback_cost")}, {"buybackCd", buyback < 0 ? "—" : timeText(buyback)},
            {"abilities", rows(snapshot.value("abilities").toObject(), true)},
            {"items", rows(snapshot.value("items").toObject(), false)}};
    }
    if (next != match_) {
        match_ = next;
        emit matchChanged();
    }
    refreshStatus();
}

void TrackerSession::setOperation(bool ok, const QString &message)
{
    operationOk_ = ok;
    operation_ = message;
    refreshStatus();
}

void TrackerSession::loadPreferences(const QString &recoveryKey)
{
    setOperation(true, tr("Чтение настроек…"));
    device_.settings({}, recoveryKey.trimmed().toLatin1());
}

void TrackerSession::savePreferences(const QVariantMap &changes, const QString &recoveryKey)
{
    const auto key = recoveryKey.trimmed().toLatin1();
    auto json = QJsonObject::fromVariantMap(changes);
    if (json.value("password").toString().isEmpty()) json.remove("password");
    if (!key.isEmpty()) {
        recoveryToken_ = steam_.token;
        if (recoveryToken_.isEmpty()) {
            for (int i = 0; i < 4; ++i) {
                recoveryToken_.append(QByteArray::number(QRandomGenerator::system()->generate64(), 16).rightJustified(16, '0'));
            }
        }
        json.insert("token", QString::fromLatin1(recoveryToken_));
    }
    setOperation(true, tr("Сохранение настроек…"));
    device_.settings(json, key);
}

void TrackerSession::uploadFirmware(const QUrl &file)
{
    if (!file.isLocalFile()) return;
    setOperation(true, tr("Отправка прошивки…"));
    device_.uploadFirmware(file.toLocalFile());
}

void TrackerSession::refreshHistory()
{
    QVariantList next;
    for (const auto &match : history_.matches()) {
        const QString result = match.result == "win" ? tr("Победа") : match.result == "loss" ? tr("Поражение") :
            match.result == "finished" ? tr("Завершён") : tr("Без результата");
        next.append(QVariantMap{{"id", match.id}, {"hero", words(match.hero)}, {"result", result},
            {"duration", match.duration < 0 ? "—" : timeText(match.duration)}, {"kda", match.kda},
            {"gpm", match.gpm < 0 ? "—" : QLocale().toString(match.gpm)},
            {"net", match.net < 0 ? "—" : QLocale().toString(match.net)},
            {"updated", QLocale().toString(match.updated, QLocale::ShortFormat)}});
    }
    if (matches_ != next) {
        matches_ = next;
        emit historyChanged();
    }
}

QVariantList TrackerSession::timeline(const QString &matchId) const
{
    const QMap<QString, QString> labels{{"kills", tr("Убийство")}, {"deaths", tr("Смерть")},
        {"assists", tr("Помощь")}, {"level", tr("Новый уровень")}, {"item", tr("Предмет появился в инвентаре")},
        {"finish", tr("Матч завершён")}};
    QVariantList result;
    for (const auto &event : history_.events(matchId)) {
        result.append(QVariantMap{{"time", timeText(event.clock)}, {"label", labels.value(event.kind, event.kind)},
            {"detail", event.kind == "item" ? words(event.detail) : event.detail}});
    }
    return result;
}

void TrackerSession::setAutostart(bool enabled)
{
    auto registry = startRegistry();
    if (enabled) registry.setValue("GSIstatTracker", '"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --tray");
    else registry.remove("GSIstatTracker");
    registry.sync();
    autostart_ = registry.contains("GSIstatTracker");
    setOperation(registry.status() == QSettings::NoError,
        registry.status() == QSettings::NoError ? tr("Автозапуск обновлён") : tr("Не удалось изменить автозапуск"));
}
