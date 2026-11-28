#pragma once

#include "net_worth.h"

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QSqlDatabase>

class MatchHistory
{
public:
    using NetWorth = NetWorthEstimator::Value;
    struct Match { QString id, hero, result, kda; int duration, gpm; NetWorth net; QDateTime updated; };
    struct Event { int clock; QString kind, detail; };
    explicit MatchHistory(const QString &path);
    ~MatchHistory();
    bool isOpen() const;
    void accept(const QJsonObject &packet, qint64 now);
    QList<Match> matches() const;
    QList<Event> events(const QString &matchId) const;
    const QList<Event> &liveEvents() const { return live_; }
    int firstObserved(const QString &item) const { return itemsSeen_.value(item, -86401); }
    int generation() const { return generation_; }
    NetWorth netWorth() const { return netWorth_; }
    void setHealthThreshold(int value) { healthThreshold_ = qBound(5, value, 75); }

private:
    void event(const QString &matchId, int clock, const QString &kind, const QString &detail);
    void loadNetWorth(const QString &matchId, const QString &hero);
    void saveNetWorth(const QString &matchId, const QString &hero);
    QString connection_, lastId_;
    QSqlDatabase database_;
    QJsonObject previous_;
    QList<Event> live_;
    QMap<QString, int> itemsSeen_;
    NetWorthEstimator estimator_;
    QString economyHero_;
    NetWorth netWorth_;
    qint64 lastPacket_ = 0, lastWrite_ = 0;
    int generation_ = 0, healthThreshold_ = 25;
    bool previousFinished_ = false, matchOpen_ = false, lowHealth_ = false;
};
