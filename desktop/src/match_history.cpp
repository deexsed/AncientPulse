#include "match_history.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QUuid>
#include <QVariant>
#include <algorithm>

namespace {
constexpr auto matchColumns = "id,hero,result,duration,kills,deaths,assists,gpm,net,net_estimated,updated,first_seen";
constexpr auto matchFilter = " WHERE (?='' OR instr(id,?)>0 OR "
    "instr(lower(replace(substr(hero,15),'_',' ')),lower(?))>0 OR instr(lower(hero),lower(?))>0) "
    "AND (?='' OR result=? OR (?='unknown' AND coalesce(result,'') NOT IN ('win','loss'))) "
    "AND coalesce(first_seen,updated)>=?";

int nullableInt(const QSqlQuery &query, int column)
{
    return query.isNull(column) ? -1 : query.value(column).toInt();
}

MatchHistory::Match readMatch(const QSqlQuery &query)
{
    QStringList kda;
    for (const int column : {4, 5, 6})
        kda.append(query.isNull(column) ? QStringLiteral("–") : query.value(column).toString());
    return {query.value(0).toString(), query.value(1).toString(), query.value(2).toString(),
        kda.join('/'), nullableInt(query, 3), nullableInt(query, 7),
        {nullableInt(query, 8), query.value(9).toBool()},
        QDateTime::fromSecsSinceEpoch(query.value(10).toLongLong()),
        query.isNull(11) ? QDateTime() : QDateTime::fromSecsSinceEpoch(query.value(11).toLongLong())};
}

void bindFilter(QSqlQuery &query, const MatchHistory::Filter &filter)
{
    for (int i = 0; i < 4; ++i) query.addBindValue(filter.term.isNull() ? QStringLiteral("") : filter.term);
    for (int i = 0; i < 3; ++i) query.addBindValue(filter.outcome.isNull() ? QStringLiteral("") : filter.outcome);
    query.addBindValue(filter.since);
}

bool isObjective(const QString &kind)
{
    return kind == "roshan_killed" || kind == "aegis_picked_up" ||
        kind == "aegis_denied" || kind == "tormentor_killed";
}

double median(QList<int> &values)
{
    std::ranges::sort(values);
    const auto middle = values.size() / 2;
    return (double(values[(values.size() - 1) / 2]) + values[middle]) / 2;
}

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

QString MatchHistory::Event::keyItem() const
{
    if (kind != "item") return {};
    static const QSet<QString> consumables{"tango", "clarity", "enchanted_mango", "flask",
        "ward_observer", "ward_sentry", "ward_dispenser", "tpscroll", "branches",
        "faerie_fire", "smoke_of_deceit", "dust", "blood_grenade"};
    const auto name = detail.section(QStringLiteral(" ×"), 0, 0);
    return consumables.contains(name) ? QString() : name;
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
        "gpm INTEGER, net INTEGER, net_estimated INTEGER NOT NULL DEFAULT 0, first_seen INTEGER)");
    bool hasNetSource = false, hasFirstSeen = false;
    bool schemaOK = matchesOK && query.exec("PRAGMA table_info(matches)");
    while (schemaOK && query.next()) {
        if (query.value(1).toString() == "net_estimated") hasNetSource = true;
        if (query.value(1).toString() == "first_seen") hasFirstSeen = true;
    }
    query.finish();
    if (schemaOK && !hasNetSource) {
        schemaOK = query.exec("ALTER TABLE matches ADD COLUMN net_estimated INTEGER NOT NULL DEFAULT 0");
    }
    if (schemaOK && !hasFirstSeen)
        schemaOK = query.exec("ALTER TABLE matches ADD COLUMN first_seen INTEGER");
    const bool eventsOK = query.exec(
        "CREATE TABLE IF NOT EXISTS events (seq INTEGER PRIMARY KEY, match_id TEXT NOT NULL,"
        "clock INTEGER NOT NULL, kind TEXT NOT NULL, detail TEXT NOT NULL)");
    if (!schemaOK || !eventsOK ||
        !query.exec("CREATE INDEX IF NOT EXISTS events_by_match ON events(match_id,seq)") ||
        !query.exec("CREATE INDEX IF NOT EXISTS matches_by_date ON matches(coalesce(first_seen,updated) DESC,id DESC)") ||
        !query.exec("CREATE INDEX IF NOT EXISTS matches_by_hero ON matches(hero)") ||
        !query.exec("CREATE UNIQUE INDEX IF NOT EXISTS events_objectives ON events(match_id,kind,detail) "
                    "WHERE kind IN ('roshan_killed','aegis_picked_up','aegis_denied','tormentor_killed')") ||
        !query.exec("CREATE TABLE IF NOT EXISTS match_samples (match_id TEXT NOT NULL, minute INTEGER NOT NULL,"
                    "clock INTEGER NOT NULL, hits INTEGER, net INTEGER, net_estimated INTEGER NOT NULL,"
                    "PRIMARY KEY(match_id,minute))") ||
        !query.exec("CREATE TABLE IF NOT EXISTS net_worth_observations (match_id TEXT NOT NULL, hero TEXT NOT NULL,"
                    "observations TEXT NOT NULL, PRIMARY KEY(match_id,hero))")) {
        query.finish();
        database_.close();
    }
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
    if (query.exec()) ++revision_;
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
        sampledMinute_ = -1;
        live_.clear();
        itemsSeen_.clear();
        objectivesSeen_.clear();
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
    const bool outcomeChanged = finished && (!previousFinished_ ||
        map.value("win_team") != previous_.value("map").toObject().value("win_team") ||
        player.value("team_name") != previous_.value("player").toObject().value("team_name"));
    if (database_.isOpen() && !id.isEmpty() && (newMatch || now - lastWrite_ >= 5000 || outcomeChanged)) {
        QString result;
        if (finished) {
            QString team = player.value("team_name").toString();
            if (team.isEmpty() && !newMatch) team = previous_.value("player").toObject().value("team_name").toString();
            QString winner = map.value("win_team").toString();
            if (team == "goodguys") team = "radiant";
            if (team == "badguys") team = "dire";
            if (winner == "goodguys") winner = "radiant";
            if (winner == "badguys") winner = "dire";
            const bool decided = (winner == "radiant" || winner == "dire") && (team == "radiant" || team == "dire");
            result = decided ? (team == winner ? "win" : "loss") : "finished";
        }
        QSqlQuery query(database_);
        query.prepare("INSERT INTO matches(id,updated,hero,result,duration,kills,deaths,assists,gpm,net,net_estimated,first_seen) "
            "VALUES(?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
            "updated=excluded.updated, hero=coalesce(excluded.hero,hero), "
            "result=CASE WHEN matches.result IN ('win','loss') AND excluded.result='finished' THEN matches.result "
            "ELSE coalesce(excluded.result,matches.result) END,"
            "duration=coalesce(excluded.duration,duration), kills=coalesce(excluded.kills,kills),"
            "deaths=coalesce(excluded.deaths,deaths), assists=coalesce(excluded.assists,assists),"
            "gpm=coalesce(excluded.gpm,gpm), net=coalesce(excluded.net,net),"
            "net_estimated=CASE WHEN excluded.net IS NULL THEN net_estimated ELSE excluded.net_estimated END");
        query.addBindValue(id);
        const auto observed = QDateTime::currentSecsSinceEpoch();
        query.addBindValue(observed);
        query.addBindValue(heroName.isEmpty() ? QVariant() : heroName);
        query.addBindValue(result.isEmpty() ? QVariant() : result);
        query.addBindValue(clock < 0 ? QVariant() : QVariant(clock));
        for (const auto &key : {QString("kills"), QString("deaths"), QString("assists"), QString("gpm")}) {
            query.addBindValue(stat(player, key));
        }
        query.addBindValue(netWorth_.gold < 0 ? QVariant(QMetaType::fromType<int>()) : QVariant(netWorth_.gold));
        query.addBindValue(netWorth_.estimated);
        query.addBindValue(observed);
        if (query.exec()) {
            lastWrite_ = now;
            ++revision_;
        }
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
    if (database_.isOpen() && !id.isEmpty()) {
        if (playing) saveSample(id, clock, player);
        saveObjectives(id, clock, map.value("game_time").toInt(-1), packet);
    }
    matchOpen_ = true;
    lastId_ = id;
    previous_ = packet;
    lastPacket_ = now;
    previousFinished_ = finished;
}

void MatchHistory::saveSample(const QString &id, int clock, const QJsonObject &player)
{
    if (clock < 0 || clock > 86400 || clock / 60 == sampledMinute_) return;
    const int hits = player.value("last_hits").toInt(-1);
    if (hits < 0 && netWorth_.gold < 0) return;
    QSqlQuery query(database_);
    query.prepare("INSERT OR IGNORE INTO match_samples VALUES(?,?,?,?,?,?)");
    query.addBindValue(id);
    query.addBindValue(clock / 60);
    query.addBindValue(clock);
    query.addBindValue(hits < 0 ? QVariant(QMetaType::fromType<int>()) : QVariant(hits));
    query.addBindValue(netWorth_.gold < 0 ? QVariant(QMetaType::fromType<int>()) : QVariant(netWorth_.gold));
    query.addBindValue(netWorth_.estimated);
    if (query.exec()) {
        sampledMinute_ = clock / 60;
        if (query.numRowsAffected() > 0) ++revision_;
    }
}

void MatchHistory::saveObjectives(const QString &id, int clock, int gameTime, const QJsonObject &packet)
{
    const auto objectives = packet.value("events").toArray();
    if (objectives.isEmpty() || clock < 0 || clock > 86400 || gameTime < 0 || gameTime > 999999) return;
    QSqlQuery query(database_);
    query.prepare("INSERT OR IGNORE INTO events(match_id,clock,kind,detail) VALUES(?,?,?,?)");
    for (const auto value : objectives) {
        const auto objective = value.toObject();
        const QString kind = objective.value("event_type").toString();
        const int at = objective.value("game_time").toInt(-1);
        const auto key = qMakePair(at, kind);
        if (!isObjective(kind) || at < 0 || at > gameTime || objectivesSeen_.contains(key)) continue;
        const int eventClock = clock - (gameTime - at);
        if (eventClock < -86400) continue;
        query.bindValue(0, id);
        query.bindValue(1, eventClock);
        query.bindValue(2, kind);
        query.bindValue(3, QString::number(at));
        if (query.exec()) {
            objectivesSeen_.insert(key);
            if (query.numRowsAffected() > 0) ++revision_;
        }
    }
}

QList<MatchHistory::Match> MatchHistory::matches() const
{
    return matches({}, -1, 0);
}

QList<MatchHistory::Match> MatchHistory::matches(const Filter &filter, int limit, int offset) const
{
    QList<Match> rows;
    if (!database_.isOpen()) return rows;
    QSqlQuery query(database_);
    query.prepare(QStringLiteral("SELECT ") + matchColumns + " FROM matches" + matchFilter +
                  " ORDER BY coalesce(first_seen,updated) DESC,id DESC LIMIT ? OFFSET ?");
    bindFilter(query, filter);
    query.addBindValue(limit);
    query.addBindValue(offset);
    if (query.exec()) while (query.next()) rows.append(readMatch(query));
    return rows;
}

MatchHistory::Summary MatchHistory::summary(const Filter &filter) const
{
    if (!database_.isOpen()) return {};
    QSqlQuery query(database_);
    query.prepare(QStringLiteral("SELECT count(*),sum(result='win'),sum(result='loss'),avg(gpm) FROM matches") + matchFilter);
    bindFilter(query, filter);
    if (!query.exec() || !query.next()) return {};
    return {query.value(0).toInt(), query.value(1).toInt(), query.value(2).toInt(),
            query.isNull(3) ? -1 : query.value(3).toDouble()};
}

std::optional<MatchHistory::Match> MatchHistory::match(const QString &id) const
{
    if (!database_.isOpen()) return {};
    QSqlQuery query(database_);
    query.prepare(QStringLiteral("SELECT ") + matchColumns + " FROM matches WHERE id=?");
    query.addBindValue(id);
    if (!query.exec() || !query.next()) return {};
    return readMatch(query);
}

QList<MatchHistory::Event> MatchHistory::events(const QString &id, bool *ok) const
{
    QList<Event> rows;
    if (ok) *ok = false;
    if (!database_.isOpen()) return rows;
    QSqlQuery query(database_);
    query.prepare("SELECT clock,kind,detail FROM events WHERE match_id=? ORDER BY clock < -86400,clock,seq");
    query.addBindValue(id);
    if (!query.exec()) return rows;
    while (query.next()) {
        const QString kind = query.value(1).toString();
        rows.append({query.value(0).toInt(), kind, isObjective(kind) ? QString() : query.value(2).toString()});
    }
    if (ok) *ok = !query.lastError().isValid();
    return rows;
}

QList<MatchHistory::Sample> MatchHistory::samples(const QString &id) const
{
    QList<Sample> rows;
    if (!database_.isOpen()) return rows;
    QSqlQuery query(database_);
    query.prepare("SELECT clock,hits,net,net_estimated FROM match_samples WHERE match_id=? ORDER BY minute");
    query.addBindValue(id);
    if (query.exec()) while (query.next())
        rows.append({query.value(0).toInt(), nullableInt(query, 1), {nullableInt(query, 2), query.value(3).toBool()}});
    return rows;
}

QList<MatchHistory::Benchmark> MatchHistory::benchmarks(const Match &current) const
{
    QList<Benchmark> result;
    if (current.hero.isEmpty() || !database_.isOpen()) return result;
    const auto points = samples(current.id);
    const auto atTen = std::ranges::find_if(points, [](const Sample &sample) {
        return sample.clock >= 600 && sample.clock <= 605 && sample.hits >= 0;
    });
    if (atTen != points.end()) {
        QSqlQuery hits(database_);
        hits.prepare("SELECT s.hits FROM match_samples s JOIN matches m ON m.id=s.match_id "
                     "WHERE m.hero=? AND m.id<>? AND s.minute=10 AND s.clock BETWEEN 600 AND 605 AND s.hits IS NOT NULL");
        hits.addBindValue(current.hero);
        hits.addBindValue(current.id);
        QList<int> values;
        if (hits.exec()) while (hits.next()) values.append(hits.value(0).toInt());
        if (!values.isEmpty()) result.append({{}, atTen->hits, int(values.size()), median(values)});
    }

    int lastCoveredMinute = -1;
    for (const auto &point : points) {
        if (point.clock / 60 != lastCoveredMinute + 1 || point.clock % 60 > 15) break;
        ++lastCoveredMinute;
    }
    if (lastCoveredMinute < 0) return result;
    QMap<QString, int> items;
    for (const auto &event : events(current.id)) {
        if (event.kind != "item" || event.clock < 0 || event.clock / 60 > lastCoveredMinute) continue;
        const auto key = event.keyItem();
        if (!key.isEmpty() && !items.contains(key)) items.insert(key, event.clock);
    }
    QSqlQuery timing(database_);
    // Materialize first observations before testing minute coverage.
    timing.prepare("WITH first_items AS (SELECT e.match_id,MIN(e.clock) AS clock FROM matches m "
                   "JOIN events e ON e.match_id=m.id WHERE m.hero=? AND m.id<>? AND e.kind='item' "
                   "AND (e.detail=? OR instr(e.detail,?)=1) AND e.clock BETWEEN 0 AND 86400 GROUP BY e.match_id) "
                   "SELECT f.clock FROM first_items f WHERE (SELECT count(*) FROM match_samples s "
                   "WHERE s.match_id=f.match_id AND s.minute<=f.clock/60 AND s.clock%60<=15)=f.clock/60+1");
    QList<Benchmark> timings;
    for (auto it = items.cbegin(); it != items.cend(); ++it) {
        timing.bindValue(0, current.hero);
        timing.bindValue(1, current.id);
        timing.bindValue(2, it.key());
        timing.bindValue(3, it.key() + QStringLiteral(" ×"));
        QList<int> values;
        if (timing.exec()) while (timing.next()) values.append(timing.value(0).toInt());
        if (!values.isEmpty()) timings.append({it.key(), it.value(), int(values.size()), median(values)});
    }
    std::ranges::sort(timings, {}, &Benchmark::current);
    result.append(timings);
    return result;
}
