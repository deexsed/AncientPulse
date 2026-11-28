#include "match_history.h"

#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QSqlQuery>
#include <QStringList>
#include <QUuid>
#include <QVariant>
#include <limits>

namespace {
QVariant stat(const QJsonObject &object, const QString &key)
{
    return object.value(key).isDouble() ? QVariant(object.value(key).toInt()) : QVariant(QMetaType::fromType<int>());
}

bool stackableConsumable(const QString &name)
{
    static const QSet<QString> items{
        "tpscroll", "tango", "tango_single", "flask", "clarity", "enchanted_mango", "faerie_fire",
        "smoke_of_deceit", "dust", "ward_observer", "ward_sentry", "blood_grenade"
    };
    return items.contains(name);
}

QMap<QString, int> inventory(const QJsonObject &items, bool countConsumableUnits = false)
{
    QMap<QString, int> counts;
    static const QRegularExpression slot("^(slot|stash|teleport)\\d+$");
    for (auto it = items.begin(); it != items.end(); ++it) {
        if (!slot.match(it.key()).hasMatch()) continue;
        const auto item = it.value().toObject();
        const auto name = item.value("name").toString();
        if (!name.startsWith("item_") || name.size() == 5 || name == "item_empty") continue;
        const auto key = name.sliced(5);
        int units = 1;
        if (countConsumableUnits && stackableConsumable(key)) {
            const int charges = item.value("item_charges").toInt(item.value("charges").toInt(1));
            if (charges >= 0 && charges <= 999) units = charges;
        }
        counts[key] += units;
    }
    return counts;
}

QStringList observedSlots(const QJsonObject &items)
{
    QStringList observed;
    static const QRegularExpression key("^(slot|stash|neutral|teleport)\\d+$");
    for (auto it = items.begin(); it != items.end(); ++it) {
        if (key.match(it.key()).hasMatch() && it.value().toObject().value("name").isString()) {
            observed.append(it.key());
        }
    }
    observed.sort();
    return observed;
}

void observePrice(QMap<QString, int> &prices, const QJsonObject &before, const QJsonObject &after)
{
    const auto oldPlayer = before.value("player").toObject(), player = after.value("player").toObject();
    const int oldGold = oldPlayer.value("gold").toInt(-1), gold = player.value("gold").toInt(-1);
    const auto oldHero = before.value("hero").toObject(), hero = after.value("hero").toObject();
    const bool deathStateKnown = (player.value("deaths").toInt(-1) >= 0 && oldPlayer.value("deaths").toInt(-1) >= 0) ||
        (hero.value("alive").isBool() && oldHero.value("alive").isBool());
    if (gold < 0 || oldGold <= gold || player.value("deaths") != oldPlayer.value("deaths") ||
        !deathStateKnown || hero.value("alive") != oldHero.value("alive") ||
        hero.value("name") != oldHero.value("name") ||
        hero.value("buyback_cooldown").toDouble(-1) > oldHero.value("buyback_cooldown").toDouble(-1)) return;

    const auto previousItems = before.value("items").toObject(), currentItems = after.value("items").toObject();
    const auto previousSlots = observedSlots(previousItems);
    if (previousSlots.isEmpty() || previousSlots != observedSlots(currentItems)) return;
    const auto previous = inventory(previousItems, true), current = inventory(currentItems, true);
    QString acquired;
    int units = 0;
    for (auto it = current.begin(); it != current.end(); ++it) {
        const int gain = it.value() - previous.value(it.key());
        if (gain <= 0) continue;
        if (!acquired.isEmpty()) return;
        acquired = it.key();
        units = gain;
    }
    if (units == 0 || prices.contains(acquired)) return;

    qint64 cost = oldGold - gold;
    for (auto it = previous.begin(); it != previous.end(); ++it) {
        const int lost = it.value() - current.value(it.key());
        if (lost <= 0) continue;
        // A consumed item is unrelated spending, while a component can roll into an upgrade.
        if (units != 1 || stackableConsumable(acquired) || stackableConsumable(it.key()) ||
            !prices.contains(it.key())) return;
        cost += qint64(prices.value(it.key())) * lost;
    }
    const qint64 unitCost = (cost + units / 2) / units;
    if (unitCost > 0 && unitCost <= 999999) prices.insert(acquired, int(unitCost));
}

MatchHistory::NetWorth calculateNetWorth(const QJsonObject &packet, const QMap<QString, int> &prices)
{
    const auto player = packet.value("player").toObject();
    const int exact = player.value("net_worth").toInt(-1);
    if (exact >= 0) return {exact, false};

    const int gold = player.value("gold").toInt(-1);
    const auto items = packet.value("items").toObject();
    if (gold < 0 || observedSlots(items).isEmpty()) return {};
    qint64 total = gold;
    const auto units = inventory(items, true);
    for (auto it = units.begin(); it != units.end(); ++it) {
        total += qint64(prices.value(it.key())) * it.value();
    }
    return total <= std::numeric_limits<int>::max() ? MatchHistory::NetWorth{int(total), true} : MatchHistory::NetWorth{};
}

QJsonObject trackedInventory(const QJsonObject &items)
{
    QJsonObject tracked;
    for (auto it = items.begin(); it != items.end(); ++it) {
        if (!it.key().startsWith("slot") || it.key().sliced(4).toInt() >= 6) continue;
        const auto item = it.value().toObject();
        const auto name = item.value("name").toString();
        if (name == "item_black_king_bar" || name == "item_blink" || name.endsWith("_blink")) {
            tracked.insert(name, item.value("cooldown"));
        }
    }
    return tracked;
}
}

MatchHistory::MatchHistory(const QString &path) : connection_(QUuid::createUuid().toString())
{
    database_ = QSqlDatabase::addDatabase("QSQLITE", connection_);
    database_.setDatabaseName(path);
    if (!database_.open()) return;
    QSqlQuery query(database_);
    query.exec("PRAGMA journal_mode=WAL");
    query.exec("PRAGMA synchronous=NORMAL");
    const bool matchesOK = query.exec(
        "CREATE TABLE IF NOT EXISTS matches (id TEXT PRIMARY KEY, updated INTEGER NOT NULL,"
        "hero TEXT, result TEXT, duration INTEGER, kills INTEGER, deaths INTEGER, assists INTEGER,"
        "gpm INTEGER, net INTEGER, net_estimated INTEGER NOT NULL DEFAULT 0)");
    bool hasNetSource = false;
    bool schemaOK = matchesOK && query.exec("PRAGMA table_info(matches)");
    while (schemaOK && query.next()) {
        if (query.value(1).toString() == "net_estimated") hasNetSource = true;
    }
    query.finish();
    if (schemaOK && !hasNetSource) {
        schemaOK = query.exec("ALTER TABLE matches ADD COLUMN net_estimated INTEGER NOT NULL DEFAULT 0");
    }
    const bool eventsOK = query.exec(
        "CREATE TABLE IF NOT EXISTS events (seq INTEGER PRIMARY KEY, match_id TEXT NOT NULL,"
        "clock INTEGER NOT NULL, kind TEXT NOT NULL, detail TEXT NOT NULL)");
    if (!schemaOK || !eventsOK) database_.close();
    else query.exec("CREATE INDEX IF NOT EXISTS events_by_match ON events(match_id,seq)");
}

MatchHistory::~MatchHistory()
{
    database_.close();
    database_ = {};
    QSqlDatabase::removeDatabase(connection_);
}

bool MatchHistory::isOpen() const { return database_.isOpen(); }

void MatchHistory::event(const QString &matchId, int clock, const QString &kind, const QString &detail)
{
    live_.prepend({clock, kind, detail});
    if (live_.size() > 24) live_.removeLast();
    if (matchId.isEmpty() || !database_.isOpen()) return;
    QSqlQuery query(database_);
    query.prepare("INSERT INTO events(match_id,clock,kind,detail) VALUES(?,?,?,?)");
    query.addBindValue(matchId);
    query.addBindValue(clock);
    query.addBindValue(kind);
    query.addBindValue(detail);
    query.exec();
}

void MatchHistory::accept(const QJsonObject &packet, qint64 now)
{
    const auto map = packet.value("map").toObject();
    const auto idNode = map.value("matchid");
    QString id = idNode.isString() ? idNode.toString() : QString::number(idNode.toInteger());
    if (!QRegularExpression("^[1-9][0-9]{0,19}$").match(id).hasMatch()) id.clear();
    const auto player = packet.value("player").toObject();
    const auto hero = packet.value("hero").toObject();
    const auto phase = map.value("game_state").toString();
    const bool playing = phase.endsWith("GAME_IN_PROGRESS") || phase.endsWith("PRE_GAME");
    const bool finished = phase.endsWith("POST_GAME") || phase.endsWith("_LAST");
    if (player.value("activity").toString() == "spectating" || (!playing && !finished) ||
        player.value("team2").isObject() || player.value("team3").isObject()) {
        lastPacket_ = 0;
        matchOpen_ = false;
        netWorth_ = {};
        return;
    }
    const auto previousHero = previous_.value("hero").toObject();
    const int clock = map.value("clock_time").toInt(-86401);
    const int oldClock = previous_.value("map").toObject().value("clock_time").toInt(-86401);
    const bool demoChanged = id.isEmpty() && ((oldClock >= 0 && clock >= -86400 && clock < oldClock - 30) ||
        (!hero.value("name").toString().isEmpty() && !previousHero.value("name").toString().isEmpty() &&
            hero.value("name") != previousHero.value("name")));
    const bool newMatch = !matchOpen_ || id != lastId_ || demoChanged || (previousFinished_ && playing);
    if (newMatch) {
        ++generation_;
        live_.clear();
        itemsSeen_.clear();
        observedPrices_.clear();
        lowHealth_ = false;
    }
    const bool continuous = !newMatch && lastPacket_ && now - lastPacket_ < 8000 && !previousFinished_;
    if (continuous && playing && now - lastPacket_ <= 3000 && oldClock >= -86400 && clock >= oldClock &&
        !map.value("paused").toBool() && !previous_.value("map").toObject().value("paused").toBool()) {
        observePrice(observedPrices_, previous_, packet);
    }
    netWorth_ = calculateNetWorth(packet, observedPrices_);
    const double maxHealth = hero.value("max_health").toDouble();
    const double hp = maxHealth > 0 ? 100 * hero.value("health").toDouble(-1) / maxHealth : -1;
    const double oldMaxHealth = previousHero.value("max_health").toDouble();
    const double oldHp = oldMaxHealth > 0 ? 100 * previousHero.value("health").toDouble(-1) / oldMaxHealth : -1;
    if (hp > healthThreshold_ + 10 || hp <= 0 || !continuous) lowHealth_ = false;
    if (continuous && clock >= -86400) {
        if (!lowHealth_ && hp > 0 && hp <= healthThreshold_ && oldHp > healthThreshold_) {
            lowHealth_ = true;
            event(id, clock, "low_hp", QString::number(int(hp)) + "%");
        }
        const auto oldPlayer = previous_.value("player").toObject();
        for (const auto &key : {QString("kills"), QString("deaths"), QString("assists")}) {
            const int oldValue = oldPlayer.value(key).toInt(-1);
            const int current = player.value(key).toInt(-1);
            if (oldValue >= 0 && current > oldValue) {
                event(id, clock, key, "+" + QString::number(current - oldValue));
            }
        }
        const int oldLevel = previousHero.value("level").toInt(-1), newLevel = hero.value("level").toInt(-1);
        if (oldLevel >= 0 && newLevel > oldLevel) event(id, clock, "level", QString::number(newLevel));
        const auto oldAbilities = previous_.value("abilities").toObject();
        const auto newAbilities = packet.value("abilities").toObject();
        for (auto it = newAbilities.begin(); it != newAbilities.end(); ++it) {
            const auto now = it.value().toObject();
            const auto before = oldAbilities.value(it.key()).toObject();
            if (now.value("ultimate").toBool() && now.value("name") == before.value("name") &&
                before.value("cooldown").toDouble(-1) > 0 && now.value("cooldown").toDouble(-1) == 0) {
                event(id, clock, "ultimate", now.value("name").toString());
            }
        }
        const auto oldItems = previous_.value("items").toObject();
        const auto newItems = packet.value("items").toObject();
        const auto oldTracked = trackedInventory(oldItems), newTracked = trackedInventory(newItems);
        for (auto it = newTracked.begin(); it != newTracked.end(); ++it) {
            if (oldTracked.value(it.key()).toDouble(-1) > 0 && it.value().toDouble(-1) == 0) {
                event(id, clock, "item_ready", it.key());
            }
        }
        const auto observed = observedSlots(oldItems);
        if (!observed.isEmpty() && observed == observedSlots(newItems)) {
            const auto before = inventory(oldItems), after = inventory(newItems);
            for (auto it = after.begin(); it != after.end(); ++it) {
                const int delta = it.value() - before.value(it.key());
                if (delta > 0) {
                    if (!itemsSeen_.contains(it.key())) itemsSeen_.insert(it.key(), clock);
                    event(id, clock, "item", it.key() + (delta == 1 ? QString() : " ×" + QString::number(delta)));
                }
            }
            for (auto it = itemsSeen_.begin(); it != itemsSeen_.end();) {
                if (!after.contains(it.key())) it = itemsSeen_.erase(it);
                else ++it;
            }
        }
    }
    if (database_.isOpen() && !id.isEmpty() &&
        (newMatch || now - lastWrite_ >= 5000 || (finished && !previousFinished_))) {
        QString result;
        if (finished) {
            QString team = player.value("team_name").toString();
            if (team.isEmpty() && !newMatch) team = previous_.value("player").toObject().value("team_name").toString();
            QString winner = map.value("win_team").toString();
            if (team == "goodguys") team = "radiant";
            if (team == "badguys") team = "dire";
            if (winner == "goodguys") winner = "radiant";
            if (winner == "badguys") winner = "dire";
            result = winner.isEmpty() || team.isEmpty() ? "finished" : team == winner ? "win" : "loss";
        }
        QSqlQuery query(database_);
        query.prepare("INSERT INTO matches(id,updated,hero,result,duration,kills,deaths,assists,gpm,net,net_estimated) "
            "VALUES(?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
            "updated=excluded.updated, hero=coalesce(excluded.hero,hero), result=coalesce(excluded.result,result),"
            "duration=coalesce(excluded.duration,duration), kills=coalesce(excluded.kills,kills),"
            "deaths=coalesce(excluded.deaths,deaths), assists=coalesce(excluded.assists,assists),"
            "gpm=coalesce(excluded.gpm,gpm), net=coalesce(excluded.net,net),"
            "net_estimated=CASE WHEN excluded.net IS NULL THEN net_estimated ELSE excluded.net_estimated END");
        const QString heroName = hero.value("name").toString();
        query.addBindValue(id);
        query.addBindValue(QDateTime::currentSecsSinceEpoch());
        query.addBindValue(heroName.isEmpty() ? QVariant() : heroName);
        query.addBindValue(result.isEmpty() ? QVariant() : result);
        query.addBindValue(clock < 0 ? QVariant() : QVariant(clock));
        for (const auto &key : {QString("kills"), QString("deaths"), QString("assists"), QString("gpm")}) {
            query.addBindValue(stat(player, key));
        }
        query.addBindValue(netWorth_.gold < 0 ? QVariant(QMetaType::fromType<int>()) : QVariant(netWorth_.gold));
        query.addBindValue(netWorth_.estimated);
        if (query.exec()) lastWrite_ = now;
    }
    if (finished && (!previousFinished_ || newMatch)) {
        if (id.isEmpty() || !database_.isOpen()) {
            event(id, clock, "finish", "");
        } else {
            QSqlQuery terminal(database_);
            terminal.prepare("SELECT 1 FROM events WHERE match_id=? AND kind='finish' LIMIT 1");
            terminal.addBindValue(id);
            if (terminal.exec() && !terminal.next()) event(id, clock, "finish", "");
        }
    }
    matchOpen_ = true;
    lastId_ = id;
    previous_ = packet;
    lastPacket_ = now;
    previousFinished_ = finished;
}

QList<MatchHistory::Match> MatchHistory::matches() const
{
    QList<Match> rows;
    if (!database_.isOpen()) return rows;
    QSqlQuery query("SELECT id,hero,result,duration,kills,deaths,assists,gpm,net,net_estimated,updated "
                    "FROM matches ORDER BY updated DESC LIMIT 150", database_);
    while (query.next()) {
        const auto value = [&query](int index) { return query.value(index).isNull() ? -1 : query.value(index).toInt(); };
        QStringList kda;
        for (int i : {4,5,6}) kda.append(value(i) < 0 ? "–" : QString::number(value(i)));
        rows.append({query.value(0).toString(), query.value(1).toString(), query.value(2).toString(),
            kda.join('/'), value(3), value(7), {value(8), query.value(9).toBool()},
            QDateTime::fromSecsSinceEpoch(query.value(10).toLongLong())});
    }
    return rows;
}

QList<MatchHistory::Event> MatchHistory::events(const QString &id) const
{
    QList<Event> rows;
    if (!database_.isOpen()) return rows;
    QSqlQuery query(database_);
    query.prepare("SELECT clock,kind,detail FROM events WHERE match_id=? ORDER BY seq LIMIT 500");
    query.addBindValue(id);
    if (query.exec()) while (query.next()) {
        rows.append({query.value(0).toInt(), query.value(1).toString(), query.value(2).toString()});
    }
    return rows;
}
