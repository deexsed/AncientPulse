#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QSqlDatabase>

class MatchHistory
{
public:
    struct Match { QString id, hero, result, kda; int duration, gpm, net; QDateTime updated; };
    struct Event { int clock; QString kind, detail; };
    explicit MatchHistory(const QString &path);
    ~MatchHistory();
    bool isOpen() const;
    void accept(const QJsonObject &packet, qint64 now);
    QList<Match> matches() const;
    QList<Event> events(const QString &matchId) const;

private:
    void event(const QString &matchId, int clock, const QString &kind, const QString &detail);
    QString connection_, lastId_;
    QSqlDatabase database_;
    QJsonObject previous_;
    qint64 lastPacket_ = 0, lastWrite_ = 0;
    bool previousFinished_ = false;
};
