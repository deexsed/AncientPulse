#include "tracker_session.h"
#include "profile_settings.h"

#include <QCoreApplication>
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QLocale>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QUrl>
#include <QtMath>
#include <algorithm>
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
    return n >= 0 && n <= 86400 ? QString::number(qCeil(n)) + QStringLiteral("s") : QStringLiteral("—");
}

QVariantList rows(const QJsonObject &values, bool abilities, const MatchHistory &history)
{
    QVariantList result;
    const auto order = [](const QString &key) {
        static const QRegularExpression pattern("^(ability|slot|neutral|teleport|stash)([0-9]{1,2})$");
        const auto match = pattern.match(key);
        if (!match.hasMatch()) return 500;
        const QStringList groups{"ability", "slot", "neutral", "teleport", "stash"};
        return 100 * int(groups.indexOf(match.captured(1))) + match.captured(2).toInt();
    };
    auto positions = values.keys();
    std::stable_sort(positions.begin(), positions.end(), [&](const QString &a, const QString &b) { return order(a) < order(b); });
    for (const auto &position : positions) {
        const auto value = values.value(position).toObject();
        const auto name = value.value("name").toString();
        if (name.isEmpty() || name == "empty" || name == "item_empty" || (abilities && name.startsWith("special_bonus_"))) continue;
        QString section;
        if (!abilities) {
            if (position.startsWith("stash")) section = QObject::tr("Stash");
            else if (position.startsWith("neutral")) section = QObject::tr("Neutral");
            else if (position.startsWith("teleport")) section = QObject::tr("Teleport");
            else if (position.startsWith("slot")) {
                section = position.sliced(4).toInt() >= 6 ? QObject::tr("Backpack") : QObject::tr("Inventory");
            }
        }
        const QString details = abilities ? QObject::tr("Level %1").arg(number(value, "level")) :
            value.value("item_charges").isDouble() ? QObject::tr("%1 · %2 charges").arg(section, number(value, "item_charges")) : section;
        const auto cd = value.value("cooldown");
        const int seen = !abilities && name.startsWith("item_") && !position.startsWith("neutral")
            ? history.firstObserved(name.sliced(5)) : -86401;
        const int level = value.value("level").toInt(-1);
        const bool passive = value.value("passive").toBool(), ultimate = value.value("ultimate").toBool();
        const QString compactName = abilities && !name.startsWith("special_bonus_")
            ? words(name.sliced(name.indexOf('_') + 1)) : words(name);
        result.append(QVariantMap{{"name", compactName}, {"key", name}, {"details", details}, {"position", position},
            {"cooldown", cd.toDouble() > 0 ? seconds(value, "cooldown") : QString()},
            {"ready", !passive && value.value("can_cast").toBool() && cd.toDouble() <= 0},
            {"muted", cd.toDouble() > 0 || (abilities && level == 0)}, {"ultimate", ultimate},
            {"neutral", position.startsWith("neutral")}, {"level", qBound(-1, level, 9)},
            {"seen", seen == -86401 ? QString() : timeText(seen)}});
    }
    return result;
}

QVariantList eventRows(const QList<MatchHistory::Event> &events, bool historical = false)
{
    const QMap<QString, QString> labels{{"kills", QObject::tr("Kill")}, {"deaths", QObject::tr("Death")},
        {"assists", QObject::tr("Assist")}, {"level", QObject::tr("Level up")},
        {"item", historical ? QObject::tr("Item first observed") : QObject::tr("Item acquired")}, {"ultimate", QObject::tr("Ultimate ready")},
        {"item_ready", QObject::tr("Item ready")}, {"low_hp", QObject::tr("Low health")},
        {"finish", QObject::tr("Match ended")}, {"roshan_killed", QObject::tr("Roshan slain")},
        {"aegis_picked_up", QObject::tr("Aegis picked up")}, {"aegis_denied", QObject::tr("Aegis denied")},
        {"tormentor_killed", QObject::tr("Tormentor slain")}};
    QVariantList result;
    for (const auto &event : events) {
        const bool named = event.kind == "item" || event.kind == "ultimate" || event.kind == "item_ready";
        result.append(QVariantMap{{"time", timeText(event.clock)}, {"clock", event.clock}, {"kind", event.kind},
            {"label", labels.value(event.kind, event.kind)}, {"detail", named ? words(event.detail) : event.detail},
            {"keyItem", historical ? event.keyItem() : QString()}});
    }
    return result;
}

QVariantList cooldowns(const QJsonObject &snapshot)
{
    QVariantList board;
    const auto add = [&board](const QString &title, const QJsonObject &entry, bool requiresLevel) {
        if (entry.isEmpty()) return;
        const auto key = entry.value("name").toString();
        if (key.isEmpty()) return;
        const auto cooldown = entry.value("cooldown").toDouble(-1);
        const bool learned = !requiresLevel || entry.value("level").toInt() > 0;
        QString state;
        if (!learned) state = QObject::tr("Unlearned");
        else if (cooldown > 0) state = seconds(entry, "cooldown");
        else if (entry.value("can_cast").isBool() && !entry.value("can_cast").toBool()) state = QObject::tr("Unavailable");
        else if (cooldown == 0) state = QObject::tr("Ready");
        else state = QStringLiteral("—");
        board.append(QVariantMap{{"title", title}, {"key", key}, {"state", state},
            {"ready", learned && cooldown == 0 && entry.value("can_cast").toBool(true)}, {"running", cooldown > 0}});
    };
    const auto abilities = snapshot.value("abilities").toObject();
    for (auto it = abilities.begin(); it != abilities.end(); ++it) {
        const auto ability = it.value().toObject();
        if (ability.value("ultimate").toBool() && !ability.value("passive").toBool()) {
            add(QObject::tr("Ultimate"), ability, true);
            break;
        }
    }
    const auto items = snapshot.value("items").toObject();
    QJsonObject blink, bkb;
    for (int i = 0; i < 6; ++i) {
        const auto item = items.value("slot" + QString::number(i)).toObject();
        const auto name = item.value("name").toString();
        if (name == "item_black_king_bar") bkb = item;
        else if (name == "item_blink" || name.endsWith("_blink")) blink = item;
    }
    add("BKB", bkb, false);
    add(QObject::tr("Blink"), blink, false);
    add(QObject::tr("Town Portal"), items.value("teleport0").toObject(), false);
    return board;
}

QByteArray csvCell(QString value)
{
    if (!value.isEmpty() && QStringLiteral("=+-@\t\r\n").contains(value.front())) value.prepend('\'');
    value.replace('"', "\"\"");
    return '"' + value.toUtf8() + '"';
}

QSettings startRegistry()
{
    return QSettings("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", QSettings::NativeFormat);
}

QByteArray newToken()
{
    QByteArray token;
    for (int i = 0; i < 4; ++i) {
        token.append(QByteArray::number(QRandomGenerator::system()->generate64(), 16).rightJustified(16, '0'));
    }
    return token;
}
}

TrackerSession::TrackerSession(const QString &directory)
    : history_(QDir(directory).filePath("matches.sqlite"))
{
    clock_.start();
    autostart_ = startRegistry().contains("AncientPulse");
    auto settings = profileSettings();
    setupComplete_ = settings.value("gsi/setupComplete", false).toBool();
    localToken_ = settings.value("gsi/token").toByteArray();
    if (!SteamConfig::isValidToken(localToken_)) localToken_.clear();
    device_.setToken(settings.value("device/token").toByteArray());
    connect(&device_, &DeviceLink::claimed, this, &TrackerSession::pairDevice);
    connect(&device_, &DeviceLink::changed, this, &TrackerSession::refreshStatus);
    connect(&device_, &DeviceLink::settingsLoaded, this, [this](const QJsonObject &settings) {
        if (settings.isEmpty()) {
            setOperation(false, tr("ESP32 returned empty settings"));
            return;
        }
        preferences_ = settings.toVariantMap();
        history_.setHealthThreshold(settings.value("hp").toInt(25));
        emit preferencesChanged();
        setOperation(true, tr("Settings loaded from ESP32"));
    });
    connect(&device_, &DeviceLink::operationFinished, this, [this](bool ok, const QString &message) {
        const auto provisioned = std::exchange(recoveryToken_, {});
        if (ok && !provisioned.isEmpty()) pairDevice(provisioned);
        progress_ = -1;
        setOperation(ok, message);
    });
    connect(&device_, &DeviceLink::uploadProgress, this, [this](int percent) {
        progress_ = percent;
        refreshStatus();
    });
    connect(&ingress_, &GsiServer::snapshotReceived, this, &TrackerSession::acceptSnapshot);
    configureGsi();
}

void TrackerSession::configureGsi()
{
    steam_ = SteamConfig::locate();
    if (device_.token().isEmpty()) {
        // Before standalone setup, the installed config held the paired ESP32 token.
        const auto previous = localToken_.isEmpty() && !steam_.token.isEmpty()
            ? steam_.token : steam_.previousDeviceToken;
        if (!previous.isEmpty()) pairDevice(previous);
    }
    if (localToken_.isEmpty() && !steam_.path.isEmpty()) {
        localToken_ = steam_.token.isEmpty() ? newToken() : steam_.token;
        profileSettings().setValue("gsi/token", localToken_);
    }
    ingress_.setToken(localToken_);
    if (!listening_) listening_ = ingress_.listen();

    configReady_ = false;
    if (steam_.path.isEmpty()) {
        configStatus_ = tr("Dota 2 was not found in Steam.");
    } else if (!listening_) {
        configStatus_ = tr("Local port 8080 is unavailable.");
    } else {
        bool changed = false;
        configReady_ = steam_.install(localToken_, &changed, &configStatus_);
        if (configReady_) {
            configStatus_ = changed ? tr("GSI configured. Restart Dota 2 if it is running.")
                                    : tr("GSI config installed");
        }
    }
    refreshStatus();
}

void TrackerSession::pairDevice(const QByteArray &token)
{
    device_.setToken(token);
    profileSettings().setValue("device/token", token);
}

void TrackerSession::completeSetup()
{
    if (setupComplete_ || receivedCount_ == 0) return;
    setupComplete_ = true;
    auto settings = profileSettings();
    settings.setValue("gsi/setupComplete", true);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        setOperation(false, tr("Could not save first-run setup completion."));
    }
    emit setupCompleteChanged();
}

void TrackerSession::refreshStatus()
{
    const qint64 gsiAge = lastPacket_ < 0 ? -1 : (clock_.elapsed() - lastPacket_) / 1000;
    const auto delivered = device_.lastDeliveredAge();
    if (gsiAge >= 8 && !match_.isEmpty()) {
        match_.clear();
        updateMatchExtras({}, false);
        emit matchChanged();
    }
    const QVariantMap next{{"connection", device_.status()}, {"address", device_.address()},
        {"gsiAge", gsiAge}, {"deliveredAge", delivered}, {"channel", device_.lastChannel()},
        {"selectedChannel", device_.selectedChannel()}, {"gameLive", !match_.isEmpty()},
        {"receivedCount", receivedCount_}, {"deliveredCount", device_.deliveredCount()},
        {"listening", listening_}, {"config", configStatus_}, {"configReady", configReady_},
        {"dotaFound", !steam_.path.isEmpty()}, {"operation", operation_},
        {"operationOk", operationOk_}, {"progress", progress_}, {"database", history_.isOpen()},
        {"autostart", autostart_}};
    if (next != status_) {
        status_ = next;
        emit statusChanged();
    }
}

void TrackerSession::acceptSnapshot(const QJsonObject &snapshot, const QByteArray &packet)
{
    lastPacket_ = clock_.elapsed();
    ++receivedCount_;
    history_.accept(snapshot, lastPacket_ + 1);
    const auto net = history_.netWorth();
    auto outgoing = GsiServer::forDevice(snapshot, packet, device_.token(), net.estimated ? net.gold : -1);
    if (!outgoing.isEmpty()) device_.submit(std::move(outgoing));
    if (configReady_) configStatus_ = tr("GSI config active");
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
        const auto fraction = [&hero](const char *key, const char *maximum) {
            const int top = hero.value(maximum).toInt();
            return top > 0 ? qBound(0.0, hero.value(key).toDouble() / top, 1.0) : 0.0;
        };
        const auto cost = hero.value("buyback_cost"), gold = player.value("gold");
        QString buybackBalance;
        if (cost.isDouble() && gold.isDouble()) {
            const qint64 balance = qint64(gold.toInt()) - cost.toInt();
            buybackBalance = balance < 0 ? tr("%1 gold short").arg(QLocale().toString(-balance)) :
                tr("%1 gold to spare").arg(QLocale().toString(balance));
        }
        const auto phaseText = phase.endsWith("POST_GAME") ? tr("Match ended") : map.value("paused").toBool() ? tr("Paused") :
            phase.endsWith("PRE_GAME") ? tr("Preparing") : tr("In progress");
        next = {{"hero", words(hero.value("name").toString())}, {"heroKey", hero.value("name").toString()},
            {"level", number(hero, "level")}, {"phase", phaseText},
            {"time", timeText(map.value("clock_time").toInt(-86401))}, {"paused", map.value("paused").toBool()},
            {"score", number(map, "radiant_score") + " : " + number(map, "dire_score")},
            {"hp", number(hero, "health") + " / " + number(hero, "max_health")},
            {"hpRatio", fraction("health", "max_health")}, {"mpRatio", fraction("mana", "max_mana")},
            {"mp", number(hero, "mana") + " / " + number(hero, "max_mana")}, {"kda", kda},
            {"hits", number(player, "last_hits") + " / " + number(player, "denies")},
            {"gold", number(player, "gold")}, {"net", net.gold < 0 ? "—" : QLocale().toString(net.gold)},
            {"netEstimated", net.estimated},
            {"netCoverage", net.estimated && net.visibleSlots > 0 ?
                tr("%1/%2 priced").arg(net.pricedSlots).arg(net.visibleSlots) : QString()},
            {"gpm", number(player, "gpm")}, {"xpm", number(player, "xpm")},
            {"buyback", number(hero, "buyback_cost")}, {"buybackCd", buyback < 0 ? "—" : timeText(buyback)},
            {"buybackBalance", buybackBalance}, {"dead", hero.value("alive").isBool() && !hero.value("alive").toBool()},
            {"respawn", timeText(hero.value("respawn_seconds").toInt(-86401))}, {"cooldowns", cooldowns(snapshot)}};
    }
    updateMatchExtras(snapshot, !next.isEmpty());
    if (next != match_) {
        match_ = next;
        emit matchChanged();
    }
    refreshStatus();
}

void TrackerSession::updateMatchExtras(const QJsonObject &snapshot, bool playing)
{
    abilities_.apply(playing ? rows(snapshot.value("abilities").toObject(), true, history_) : QVariantList());
    items_.apply(playing ? rows(snapshot.value("items").toObject(), false, history_) : QVariantList());
    const auto events = playing ? eventRows(history_.liveEvents()) : QVariantList();
    if (events != liveEvents_) {
        liveEvents_ = events;
        emit liveEventsChanged();
    }
    const auto chart = playing ? economyTrend(snapshot.value("map").toObject(), snapshot.value("player").toObject()) : QVariantList();
    if (chart != trend_) {
        trend_ = chart;
        emit trendChanged();
    }
}

QVariantList TrackerSession::economyTrend(const QJsonObject &map, const QJsonObject &player)
{
    if (trendGeneration_ != history_.generation()) {
        minutes_.clear();
        trendGeneration_ = history_.generation();
    }
    const int clock = map.value("clock_time").toInt(-1);
    if (clock < 0 || clock > 86400) return {};
    const int minute = clock / 60, hits = player.value("last_hits").toInt(-1);
    auto &current = minutes_[minute];
    if (current.firstHits < 0 && hits >= 0) {
        current.firstHits = hits;
        if (minutes_.contains(minute - 1) && minutes_.value(minute - 1).lastHits >= 0) {
            current.firstHits = minutes_.value(minute - 1).lastHits;
        }
    }
    if (hits >= 0) current.lastHits = hits;
    if (player.value("gpm").isDouble()) current.gpm = player.value("gpm").toInt();
    while (!minutes_.isEmpty() && minutes_.firstKey() < minute - 4) minutes_.erase(minutes_.begin());
    QVariantList result;
    for (int at = qMax(0, minute - 4); at <= minute; ++at) {
        const auto point = minutes_.value(at);
        const int diff = point.firstHits < 0 || point.lastHits < point.firstHits ? -1 : point.lastHits - point.firstHits;
        result.append(QVariantMap{{"minute", at}, {"hits", diff}, {"gpm", point.gpm}});
    }
    return result;
}

void TrackerSession::setOperation(bool ok, const QString &message)
{
    operationOk_ = ok;
    operation_ = message;
    refreshStatus();
}

void TrackerSession::loadPreferences(const QString &recoveryKey)
{
    setOperation(true, tr("Reading settings…"));
    device_.settings({}, recoveryKey.trimmed().toLatin1());
}

void TrackerSession::savePreferences(const QVariantMap &changes, const QString &recoveryKey)
{
    const auto key = recoveryKey.trimmed().toLatin1();
    auto json = QJsonObject::fromVariantMap(changes);
    if (json.value("password").toString().isEmpty()) json.remove("password");
    if (!key.isEmpty()) {
        recoveryToken_ = device_.token().isEmpty() ? newToken() : device_.token();
        json.insert("token", QString::fromLatin1(recoveryToken_));
    }
    setOperation(true, tr("Saving settings…"));
    device_.settings(json, key);
}

void TrackerSession::uploadFirmware(const QUrl &file)
{
    if (!file.isLocalFile()) return;
    setOperation(true, tr("Uploading firmware…"));
    device_.uploadFirmware(file.toLocalFile());
}

QVariantMap TrackerSession::historyPage(const QString &term, const QString &outcome, int days, int page) const
{
    constexpr int pageSize = 40;
    const auto since = days == 7 || days == 30 ? QDateTime::currentDateTime().addDays(-days).toSecsSinceEpoch() : 0;
    const MatchHistory::Filter filter{term.trimmed(), outcome, since};
    const auto stats = history_.summary({filter.term, {}, filter.since});
    const int count = outcome.isEmpty() ? stats.count : history_.summary(filter).count;
    const int lastPage = qMax(0, (count - 1) / pageSize);
    const int index = qBound(0, page, lastPage);
    QVariantList rows;
    for (const auto &match : history_.matches(filter, pageSize, index * pageSize)) {
        const QString result = match.result == "win" ? tr("Win") : match.result == "loss" ? tr("Loss") :
            match.result == "finished" ? tr("Outcome unknown") : tr("Result unavailable");
        const auto date = match.firstSeen.isValid() ? match.firstSeen : match.updated;
        const auto formatted = QLocale().toString(date, QLocale::ShortFormat);
        rows.append(QVariantMap{{"id", match.id}, {"hero", words(match.hero)}, {"heroKey", match.hero},
            {"result", result}, {"resultKey", match.result},
            {"duration", match.duration < 0 ? "—" : timeText(match.duration)}, {"seconds", match.duration},
            {"kda", match.kda}, {"gpm", match.gpm < 0 ? "—" : QLocale().toString(match.gpm)},
            {"net", match.net.gold < 0 ? "—" : QLocale().toString(match.net.gold)},
            {"netEstimated", match.net.estimated && match.net.gold >= 0},
            {"date", match.firstSeen.isValid() ? formatted : tr("Updated %1").arg(formatted)}});
    }
    const int decided = stats.wins + stats.losses;
    return {{"rows", rows}, {"count", stats.count}, {"wins", stats.wins}, {"losses", stats.losses},
        {"decided", decided}, {"winRate", decided ? tr("%1%").arg(QLocale().toString(100.0 * stats.wins / decided, 'f', 1)) : "—"},
        {"gpm", stats.averageGpm >= 0 ? QLocale().toString(qRound(stats.averageGpm)) : "—"},
        {"index", index}, {"pages", lastPage + 1}, {"filteredCount", count}};
}

QVariantMap TrackerSession::historyDetails(const QString &matchId) const
{
    QVariantList points;
    for (const auto &sample : history_.samples(matchId)) {
        points.append(QVariantMap{{"clock", sample.clock}, {"time", timeText(sample.clock)},
            {"hits", sample.hits}, {"net", sample.net.gold}, {"estimated", sample.net.estimated}});
    }
    return {{"points", points}, {"events", eventRows(history_.events(matchId), true)}};
}

QVariantList TrackerSession::historyComparison(const QString &matchId) const
{
    const auto match = history_.match(matchId);
    if (!match) return {};
    QVariantList rows;
    const auto timing = [](double seconds) {
        if (seconds == qRound(seconds)) return timeText(qRound(seconds));
        return timeText(int(seconds)) + QLocale().decimalPoint() + '5';
    };
    for (const auto &entry : history_.benchmarks(*match)) {
        const bool hits = entry.item.isEmpty();
        rows.append(QVariantMap{{"label", hits ? tr("Last hits near 10:00") : words(entry.item)},
            {"current", hits ? QLocale().toString(entry.current) : timeText(entry.current)},
            {"median", hits ? QLocale().toString(entry.median, 'f', entry.median == qRound(entry.median) ? 0 : 1)
                            : timing(entry.median)},
            {"count", entry.count}});
    }
    return rows;
}

void TrackerSession::copyMatchId(const QString &matchId) const
{
    if (!matchId.isEmpty()) QGuiApplication::clipboard()->setText(matchId);
}

void TrackerSession::exportMatch(const QString &matchId, const QUrl &file)
{
    if (!file.isLocalFile()) return;
    const auto match = history_.match(matchId);
    if (!match) {
        setOperation(false, tr("This match is no longer in history"));
        return;
    }
    bool eventsOk = false;
    const auto events = history_.events(matchId, &eventsOk);
    if (!eventsOk) {
        setOperation(false, tr("Could not read match events"));
        return;
    }
    QSaveFile output(file.toLocalFile());
    if (!output.open(QIODevice::WriteOnly)) {
        setOperation(false, tr("Could not open CSV file"));
        return;
    }
    const auto line = [&output](const QStringList &columns) {
        QByteArray row;
        for (const auto &column : columns) {
            if (!row.isEmpty()) row += ',';
            row += csvCell(column);
        }
        row += "\r\n";
        return output.write(row) == row.size();
    };
    bool ok = output.write("\xef\xbb\xbf") == 3 &&
        line({"Match ID", "Hero", "Result", "Duration", "K/D/A", "GPM", "Net worth", "Net worth estimated"}) &&
        line({match->id, words(match->hero), match->result, timeText(match->duration), match->kda,
            QString::number(match->gpm), match->net.gold < 0 ? QString() : QString::number(match->net.gold),
            match->net.gold < 0 ? QString() : match->net.estimated ? "Yes" : "No"}) &&
        line({"Time", "Event", "Detail"});
    for (const auto &event : eventRows(events, true)) {
        const auto data = event.toMap();
        ok = ok && line({data.value("time").toString(), data.value("label").toString(), data.value("detail").toString()});
    }
    ok = ok && output.commit();
    setOperation(ok, ok ? tr("Match exported to CSV") : tr("Could not save CSV"));
}

void TrackerSession::copyDiagnostics() const
{
    const auto number = [this](const QString &key) {
        const auto age = status_.value(key).toLongLong();
        return age < 0 ? tr("none") : tr("%1s ago").arg(age);
    };
    QGuiApplication::clipboard()->setText(QStringList{
        QGuiApplication::applicationDisplayName(),
        tr("GSI 127.0.0.1:8080: %1").arg(listening_ ? tr("listening") : tr("port unavailable")),
        tr("Dota 2 packet: %1").arg(number("gsiAge")),
        tr("Packets received: %1").arg(receivedCount_),
        device_.status(),
        tr("ESP32 acknowledgement: %1").arg(number("deliveredAge")),
        tr("Packets acknowledged: %1").arg(device_.deliveredCount()),
        configStatus_}.join('\n'));
}

void TrackerSession::setAutostart(bool enabled)
{
    auto registry = startRegistry();
    if (enabled) registry.setValue("AncientPulse", '"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --tray");
    else registry.remove("AncientPulse");
    registry.sync();
    autostart_ = registry.contains("AncientPulse");
    setOperation(registry.status() == QSettings::NoError,
        registry.status() == QSettings::NoError ? tr("Startup preference saved") : tr("Could not change startup preference"));
}
