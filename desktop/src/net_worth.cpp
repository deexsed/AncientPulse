#include "net_worth.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <limits>
#include <utility>

namespace {
constexpr qint64 PurchaseWindow = 2500;
constexpr int MaxItemPrice = 999999;

bool stackableConsumable(const QString &name)
{
    static const QSet<QString> items{
        "tpscroll", "tango", "tango_single", "flask", "clarity", "enchanted_mango", "faerie_fire",
        "smoke_of_deceit", "dust", "ward_observer", "ward_sentry", "blood_grenade"
    };
    return items.contains(name);
}

bool validItem(const QString &name)
{
    static const QRegularExpression pattern("^[a-z0-9_]{1,80}$");
    return pattern.match(name).hasMatch() && name != "empty";
}

QJsonObject encode(const QMap<QString, int> &values)
{
    QJsonObject result;
    for (auto it = values.cbegin(); it != values.cend(); ++it) result.insert(it.key(), it.value());
    return result;
}

QMap<QString, int> decode(const QJsonObject &object, int max)
{
    QMap<QString, int> result;
    for (auto it = object.begin(); it != object.end(); ++it) {
        const int amount = it.value().toInt();
        if (validItem(it.key()) && amount > 0 && amount <= max) result.insert(it.key(), amount);
    }
    return result;
}

bool take(QMap<QString, int> &available, const QMap<QString, int> &wanted)
{
    for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
        if (available.value(it.key()) < it.value()) return false;
    }
    for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) available[it.key()] -= it.value();
    return true;
}
}

NetWorthEstimator::Frame NetWorthEstimator::readFrame(const QJsonObject &packet, qint64 now)
{
    const auto player = packet.value("player").toObject();
    const auto hero = packet.value("hero").toObject();
    const auto map = packet.value("map").toObject();
    Frame frame;
    frame.at = now;
    frame.gold = player.value("gold").toInt(-1);
    frame.clock = map.value("clock_time").toInt(-86401);
    frame.paused = map.value("paused").toBool();
    frame.hero = hero.value("name").toString();
    frame.deaths = player.value("deaths").toInt(-1);
    const auto alive = hero.value("alive");
    if (alive.isBool()) frame.alive = alive.toBool() ? 1 : 0;
    frame.buyback = hero.value("buyback_cooldown").toInt(-1);

    static const QRegularExpression slot("^(slot[0-8]|stash[0-5]|teleport0)$");
    const auto items = packet.value("items").toObject();
    for (auto it = items.begin(); it != items.end(); ++it) {
        if (!slot.match(it.key()).hasMatch()) continue;
        const auto item = it.value().toObject();
        const auto name = item.value("name");
        if (!name.isString() || name.toString().isEmpty()) continue;
        frame.observedSlots.append(it.key());
        const QString id = name.toString();
        if (!id.startsWith("item_") || !validItem(id.sliced(5))) continue;
        const QString key = id.sliced(5);
        int units = 1;
        if (stackableConsumable(key)) {
            const int charges = item.value("item_charges").toInt(item.value("charges").toInt(1));
            if (charges >= 0 && charges <= 999) units = charges;
        }
        if (units == 0) continue;
        frame.stacks.append({key, units});
        frame.items[key] += units;
    }
    frame.observedSlots.sort();
    return frame;
}

bool NetWorthEstimator::continuous(const Frame &before, const Frame &after)
{
    return !before.hero.isEmpty() && before.hero == after.hero &&
        before.gold >= 0 && after.gold >= 0 && before.clock >= -86400 && after.clock >= before.clock &&
        after.at > before.at && after.at - before.at <= 3000 && !before.paused && !after.paused &&
        (before.deaths >= 0 || before.alive >= 0) && before.deaths == after.deaths &&
        before.alive == after.alive && after.buyback <= before.buyback &&
        !before.observedSlots.isEmpty() && before.observedSlots == after.observedSlots;
}

void NetWorthEstimator::settleChange(int spent, bool direct)
{
    if (!change_) return;
    const auto change = std::exchange(change_, std::nullopt);
    if (!change->canCarry) return;
    qint64 remaining = change->carried + spent;
    if (remaining <= 0 || remaining > std::numeric_limits<int>::max()) return;

    Counts unknown;
    for (auto it = change->gained.cbegin(); it != change->gained.cend(); ++it) {
        const int known = prices_.value(it.key());
        if (known == 0 || change->gained.size() == 1) unknown.insert(it.key(), it.value());
        else remaining -= qint64(known) * it.value();
    }
    if (remaining <= 0 || unknown.isEmpty()) return;
    if (unknown.size() > 1) {
        bundles_.append({unknown, int(remaining)});
        dirty_ = true;
        return;
    }

    const auto key = unknown.firstKey();
    const int units = unknown.first();
    const qint64 price = (remaining + units / 2) / units;
    // Repeated purchases can recover value masked by income in an earlier sample.
    const int previous = prices_.value(key);
    if ((previous == 0 || direct) && price > previous && price <= MaxItemPrice) {
        prices_.insert(key, int(price));
        dirty_ = true;
    }
}

NetWorthEstimator::Valuation NetWorthEstimator::valueItems(Counts available) const
{
    Valuation value;
    for (const auto &bundle : bundles_) {
        if (!take(available, bundle.items)) continue;
        value.gold += bundle.gold;
        for (auto it = bundle.items.cbegin(); it != bundle.items.cend(); ++it) value.units[it.key()] += it.value();
    }
    for (auto it = available.cbegin(); it != available.cend(); ++it) {
        const int price = prices_.value(it.key());
        if (price <= 0 || it.value() <= 0) continue;
        value.gold += qint64(price) * it.value();
        value.units[it.key()] += it.value();
    }
    return value;
}

void NetWorthEstimator::pruneBundles(Counts available)
{
    for (auto it = bundles_.begin(); it != bundles_.end();) {
        bool unresolved = false;
        qint64 knownGold = 0;
        for (auto member = it->items.cbegin(); member != it->items.cend(); ++member) {
            const int price = prices_.value(member.key());
            if (price == 0) unresolved = true;
            knownGold += qint64(price) * member.value();
        }
        if (unresolved && knownGold < it->gold && take(available, it->items)) {
            ++it;
        } else {
            it = bundles_.erase(it);
            dirty_ = true;
        }
    }
}

void NetWorthEstimator::observe(const Frame &current, bool playing)
{
    if (!playing || !previous_ || !continuous(*previous_, current)) {
        // A terminal frame can settle a pending craft, but a broken feed cannot match a purchase.
        if (!playing && previous_ && continuous(*previous_, current) && previous_->items == current.items) {
            settleChange(0);
        }
        change_.reset();
        spend_.reset();
        released_.reset();
        return;
    }
    if (spend_ && current.at - spend_->at > PurchaseWindow) spend_.reset();
    if (released_ && current.at - released_->at > PurchaseWindow) released_.reset();
    if (change_ && current.at - change_->at > PurchaseWindow) settleChange(0);

    Counts gained, lost;
    for (auto it = current.items.cbegin(); it != current.items.cend(); ++it) {
        const int delta = it.value() - previous_->items.value(it.key());
        if (delta > 0) gained.insert(it.key(), delta);
    }
    bool removed = false;
    for (auto it = previous_->items.cbegin(); it != previous_->items.cend(); ++it) {
        const int delta = it.value() - current.items.value(it.key());
        if (delta <= 0) continue;
        removed = true;
        if (!stackableConsumable(it.key())) lost.insert(it.key(), delta);
    }
    const int spent = qMax(0, previous_->gold - current.gold);
    const bool credited = current.gold > previous_->gold;
    const auto carried = valueItems(lost);
    if (gained.isEmpty()) {
        if (removed) {
            change_.reset();
            released_.reset();
            // An upgrade can remove components in one frame and add the result in the next.
            if (!credited && carried.units == lost && carried.gold > 0 &&
                carried.gold <= std::numeric_limits<int>::max()) {
                released_ = TimedGold{int(carried.gold), current.at};
                if (spent > 0) spend_ = TimedGold{spent, current.at};
            } else {
                spend_.reset();
            }
        } else if (spent > 0 && change_) {
            settleChange(spent);
        } else if (spent > 0) {
            spend_ = TimedGold{spent, current.at};
        } else if (credited && released_) {
            released_.reset();
            spend_.reset();
        }
        return;
    }

    // An unrelated inventory change ends the previous open observation.
    settleChange(0);
    const auto released = std::exchange(released_, std::nullopt);
    if ((removed || released) && credited) {
        spend_.reset();
        return;
    }
    bool durable = true;
    for (auto it = gained.cbegin(); it != gained.cend(); ++it) {
        if (stackableConsumable(it.key())) durable = false;
    }
    const bool canCarry = (lost.isEmpty() && !released) || (durable && carried.units == lost);
    change_ = Change{std::move(gained), carried.gold + (released ? released->gold : 0), current.at, canCarry};
    const int debit = spent > 0 ? spent : spend_ ? spend_->gold : 0;
    spend_.reset();
    if (debit > 0) settleChange(debit, spent > 0 && lost.isEmpty() && !released);
}

NetWorthEstimator::Value NetWorthEstimator::accept(const QJsonObject &packet, qint64 now, bool playing)
{
    auto current = readFrame(packet, now);
    observe(current, playing);
    if (!current.observedSlots.isEmpty() && (!previous_ || previous_->observedSlots == current.observedSlots)) {
        pruneBundles(current.items);
    }
    auto valued = valueItems(current.items);
    const int exact = packet.value("player").toObject().value("net_worth").toInt(-1);
    Value result;
    if (exact >= 0) {
        result.gold = exact;
    } else if (current.gold >= 0 && !current.observedSlots.isEmpty() &&
               valued.gold + current.gold <= std::numeric_limits<int>::max()) {
        result = {int(valued.gold + current.gold), true, 0, int(current.stacks.size())};
        for (const auto &[key, units] : current.stacks) {
            if (valued.units.value(key) < units) continue;
            valued.units[key] -= units;
            ++result.pricedSlots;
        }
    }
    previous_ = std::move(current);
    return result;
}

QJsonObject NetWorthEstimator::save() const
{
    QJsonArray bundles;
    for (const auto &bundle : bundles_) {
        bundles.append(QJsonObject{{"items", encode(bundle.items)}, {"gold", bundle.gold}});
    }
    return {{"prices", encode(prices_)}, {"bundles", bundles}};
}

void NetWorthEstimator::restore(const QJsonObject &saved)
{
    *this = {};
    prices_ = decode(saved.value("prices").toObject(), MaxItemPrice);
    for (const auto row : saved.value("bundles").toArray()) {
        const auto bundle = row.toObject();
        const auto items = decode(bundle.value("items").toObject(), 16 * 999);
        const int gold = bundle.value("gold").toInt();
        if (gold > 0 && items.size() > 1) bundles_.append({items, gold});
    }
}
