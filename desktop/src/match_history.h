#pragma once

#include "net_worth.h"

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QSet>
#include <QSqlDatabase>
#include <optional>

class MatchHistory
{
public:
    using NetWorth = NetWorthEstimator::Value;
    struct Match { QString id, hero, result, kda; int duration, gpm; NetWorth net; QDateTime updated, firstSeen; };
    struct Event {
        int clock;
        QString kind, detail;
        QString keyItem() const;
    };
    struct Filter { QString term, outcome; qint64 since = 0; };
    struct Summary { int count = 0, wins = 0, losses = 0; double averageGpm = -1; };
    struct Sample { int clock, hits; NetWorth net; };
    struct Benchmark { QString item; int current, count; double median; };
    explicit MatchHistory(const QString &path);
    ~MatchHistory();
    bool isOpen() const;
    void accept(const QJsonObject &packet, qint64 now);
    QList<Match> matches() const;
    QList<Match> matches(const Filter &filter, int limit, int offset) const;
    Summary summary(const Filter &filter) const;
    std::optional<Match> match(const QString &id) const;
    QList<Event> events(const QString &matchId, bool *ok = nullptr) const;
    QList<Sample> samples(const QString &matchId) const;
    QList<Benchmark> benchmarks(const Match &match) const;
    quint64 revision() const { return revision_; }
    const QList<Event> &liveEvents() const { return live_; }
    int firstObserved(const QString &item) const { return itemsSeen_.value(item, -86401); }
    int generation() const { return generation_; }
    NetWorth netWorth() const { return netWorth_; }
    void setHealthThreshold(int value) { healthThreshold_ = qBound(5, value, 75); }

private:
    void event(const QString &matchId, int clock, const QString &kind, const QString &detail);
    void saveSample(const QString &id, int clock, const QJsonObject &player);
    void saveObjectives(const QString &id, int clock, int gameTime, const QJsonObject &packet);
    void loadNetWorth(const QString &matchId, const QString &hero);
    void saveNetWorth(const QString &matchId, const QString &hero);
    QString connection_, lastId_;
    QSqlDatabase database_;
    QJsonObject previous_;
    QList<Event> live_;
    QMap<QString, int> itemsSeen_;
    QSet<QPair<int, QString>> objectivesSeen_;
    NetWorthEstimator estimator_;
    QString economyHero_;
    NetWorth netWorth_;
    qint64 lastPacket_ = 0, lastWrite_ = 0;
    quint64 revision_ = 0;
    int sampledMinute_ = -1;
    int generation_ = 0, healthThreshold_ = 25;
    bool previousFinished_ = false, matchOpen_ = false, lowHealth_ = false;
};
