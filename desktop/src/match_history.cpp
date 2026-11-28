#include "match_history.h"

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
    const QRegularExpression key("^(slot|stash|neutral|teleport)\\d+$");
    for (auto it = items.begin(); it != items.end(); ++it) {
        const QString name = it.value().toObject().value("name").toString();
        if (key.match(it.key()).hasMatch() && name.startsWith("item_") && name != "item_empty") {
            ++counts[name.sliced(5)];
        }
    }
    return counts;
}

QStringList observedSlots(const QJsonObject &items)
{
    QStringList observed;
    const QRegularExpression key("^(slot|stash|neutral|teleport)\\d+$");
    for (auto it = items.begin(); it != items.end(); ++it) {
        if (key.match(it.key()).hasMatch() && it.value().toObject().value("name").isString()) {
            observed.append(it.key());
        }
    }
    observed.sort();
    return observed;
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
        "gpm INTEGER, net INTEGER)");
    const bool eventsOK = query.exec(
        "CREATE TABLE IF NOT EXISTS events (seq INTEGER PRIMARY KEY, match_id TEXT NOT NULL,"
        "clock INTEGER NOT NULL, kind TEXT NOT NULL, detail TEXT NOT NULL)");
    if (!matchesOK || !eventsOK) database_.close();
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
    if (!database_.isOpen()) return;
    const auto map = packet.value("map").toObject();
    const auto idNode = map.value("matchid");
    const QString id = idNode.isString() ? idNode.toString() : QString::number(idNode.toInteger());
    const auto player = packet.value("player").toObject();
    const auto hero = packet.value("hero").toObject();
    const auto phase = map.value("game_state").toString();
    const bool playing = phase.endsWith("GAME_IN_PROGRESS") || phase.endsWith("PRE_GAME");
    const bool finished = phase.endsWith("POST_GAME") || phase.endsWith("_LAST");
    if (!QRegularExpression("^[1-9][0-9]{0,19}$").match(id).hasMatch() ||
        player.value("activity").toString() == "spectating" || (!playing && !finished)) {
        lastPacket_ = 0;
        return;
    }
    const bool newMatch = id != lastId_;
    const auto previousHero = previous_.value("hero").toObject();
    const int clock = map.value("clock_time").toInt(-86401);
    const bool continuous = !newMatch && lastPacket_ && now - lastPacket_ < 8000 && !previousFinished_;
    if (continuous && clock >= -86400) {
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
        const auto oldItems = previous_.value("items").toObject();
        const auto newItems = packet.value("items").toObject();
        const auto observed = observedSlots(oldItems);
        if (!observed.isEmpty() && observed == observedSlots(newItems)) {
            const auto before = inventory(oldItems), after = inventory(newItems);
            for (auto it = after.begin(); it != after.end(); ++it) {
                const int delta = it.value() - before.value(it.key());
                if (delta > 0) event(id, clock, "item", it.key() +
                    (delta == 1 ? QString() : " ×" + QString::number(delta)));
            }
        }
    }
    if (newMatch || now - lastWrite_ >= 5000 || (finished && !previousFinished_)) {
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
        query.prepare("INSERT INTO matches VALUES(?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
            "updated=excluded.updated, hero=coalesce(excluded.hero,hero), result=coalesce(excluded.result,result),"
            "duration=coalesce(excluded.duration,duration), kills=coalesce(excluded.kills,kills),"
            "deaths=coalesce(excluded.deaths,deaths), assists=coalesce(excluded.assists,assists),"
            "gpm=coalesce(excluded.gpm,gpm), net=coalesce(excluded.net,net)");
        const QString heroName = hero.value("name").toString();
        query.addBindValue(id);
        query.addBindValue(QDateTime::currentSecsSinceEpoch());
        query.addBindValue(heroName.isEmpty() ? QVariant() : heroName);
        query.addBindValue(result.isEmpty() ? QVariant() : result);
        query.addBindValue(clock < 0 ? QVariant() : QVariant(clock));
        for (const auto &key : {QString("kills"), QString("deaths"), QString("assists"), QString("gpm"),
                               QString("net_worth")}) query.addBindValue(stat(player, key));
        if (query.exec()) lastWrite_ = now;
    }
    if (finished && (!previousFinished_ || newMatch)) {
        QSqlQuery terminal(database_);
        terminal.prepare("SELECT 1 FROM events WHERE match_id=? AND kind='finish' LIMIT 1");
        terminal.addBindValue(id);
        if (terminal.exec() && !terminal.next()) event(id, clock, "finish", "");
    }
    lastId_ = id;
    previous_ = packet;
    lastPacket_ = now;
    previousFinished_ = finished;
}

QList<MatchHistory::Match> MatchHistory::matches() const
{
    QList<Match> rows;
    if (!database_.isOpen()) return rows;
    QSqlQuery query("SELECT id,hero,result,duration,kills,deaths,assists,gpm,net,updated "
                    "FROM matches ORDER BY updated DESC LIMIT 150", database_);
    while (query.next()) {
        const auto value = [&query](int index) { return query.value(index).isNull() ? -1 : query.value(index).toInt(); };
        QStringList kda;
        for (int i : {4,5,6}) kda.append(value(i) < 0 ? "–" : QString::number(value(i)));
        rows.append({query.value(0).toString(), query.value(1).toString(), query.value(2).toString(),
            kda.join('/'), value(3), value(7), value(8),
            QDateTime::fromSecsSinceEpoch(query.value(9).toLongLong())});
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
