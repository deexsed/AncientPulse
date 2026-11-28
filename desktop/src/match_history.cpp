#include "match_history.h"

#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QStringList>
#include <QUuid>
#include <QVariant>

namespace {
QVariant stat(const QJsonObject &object, const QString &key)
{
    return object.value(key).isDouble() ? QVariant(object.value(key).toInt()) : QVariant(QMetaType::fromType<int>());
}

QMap<QString, int> inventory(const QJsonObject &items)
{
    QMap<QString, int> counts;
    static const QRegularExpression slot("^(slot|stash|teleport)\\d+$");
    for (auto it = items.begin(); it != items.end(); ++it) {
        const QString name = it.value().toObject().value("name").toString();
        if (slot.match(it.key()).hasMatch() && name.startsWith("item_") && name.size() > 5 && name != "item_empty") {
            ++counts[name.sliced(5)];
        }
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
    if (!schemaOK || !eventsOK) {
        database_.close();
        return;
    }
    query.exec("CREATE INDEX IF NOT EXISTS events_by_match ON events(match_id,seq)");
    query.exec("CREATE TABLE IF NOT EXISTS net_worth_observations (match_id TEXT NOT NULL, hero TEXT NOT NULL,"
               "observations TEXT NOT NULL, PRIMARY KEY(match_id,hero))");
}

MatchHistory::~MatchHistory()
{
    database_.close();
    database_ = {};
    QSqlDatabase::removeDatabase(connection_);
}

bool MatchHistory::isOpen() const { return database_.isOpen(); }

void MatchHistory::loadNetWorth(const QString &matchId, const QString &hero)
{
    estimator_ = {};
    if (!database_.isOpen() || matchId.isEmpty() || hero.isEmpty()) return;
    QSqlQuery query(database_);
    query.prepare("SELECT observations FROM net_worth_observations WHERE match_id=? AND hero=?");
    query.addBindValue(matchId);
    query.addBindValue(hero);
    if (query.exec() && query.next()) {
        estimator_.restore(QJsonDocument::fromJson(query.value(0).toByteArray()).object());
    }
}

void MatchHistory::saveNetWorth(const QString &matchId, const QString &hero)
{
    if (!estimator_.dirty() || !database_.isOpen() || matchId.isEmpty() || hero.isEmpty()) return;
    QSqlQuery query(database_);
    query.prepare("INSERT INTO net_worth_observations VALUES(?,?,?) ON CONFLICT(match_id,hero) "
                  "DO UPDATE SET observations=excluded.observations");
    query.addBindValue(matchId);
    query.addBindValue(hero);
    query.addBindValue(QString::fromUtf8(QJsonDocument(estimator_.save()).toJson(QJsonDocument::Compact)));
    if (query.exec()) estimator_.markSaved();
}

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
        lowHealth_ = false;
    }
    const bool continuous = !newMatch && lastPacket_ && now - lastPacket_ < 8000 && !previousFinished_;
    const auto heroName = hero.value("name").toString();
    if (newMatch || (!heroName.isEmpty() && heroName != economyHero_)) {
        economyHero_ = heroName;
        loadNetWorth(id, economyHero_);
    }
    netWorth_ = estimator_.accept(packet, now, playing);
    saveNetWorth(id, economyHero_);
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
