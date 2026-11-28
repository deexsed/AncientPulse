#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QStringList>
#include <optional>

class NetWorthEstimator
{
public:
    struct Value { int gold = -1; bool estimated = false; int pricedSlots = 0, visibleSlots = 0; };

    Value accept(const QJsonObject &packet, qint64 now, bool playing);
    QJsonObject save() const;
    void restore(const QJsonObject &saved);
    bool dirty() const { return dirty_; }
    void markSaved() { dirty_ = false; }

private:
    using Counts = QMap<QString, int>;

    struct Frame {
        Counts items;
        QList<QPair<QString, int>> stacks;
        QStringList observedSlots;
        QString hero;
        int gold = -1, clock = -86401, deaths = -1, alive = -1, buyback = -1;
        bool paused = false;
        qint64 at = 0;
    };
    struct Change {
        Counts gained;
        qint64 carried = 0, at = 0;
        bool canCarry = false;
    };
    struct TimedGold { int gold; qint64 at; };
    struct Bundle { Counts items; int gold; };
    struct Valuation { Counts units; qint64 gold = 0; };

    static Frame readFrame(const QJsonObject &packet, qint64 now);
    static bool continuous(const Frame &before, const Frame &after);
    void observe(const Frame &current, bool playing);
    void settleChange(int spent, bool direct = false);
    Valuation valueItems(Counts available) const;
    void pruneBundles(Counts available);

    std::optional<Frame> previous_;
    std::optional<TimedGold> spend_, released_;
    std::optional<Change> change_;
    Counts prices_;
    QList<Bundle> bundles_;
    bool dirty_ = false;
};
