#include "loadout_model.h"

#include <algorithm>
#include <utility>

int LoadoutModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant LoadoutModel::data(const QModelIndex &index, int role) const
{
    return index.isValid() && index.row() < count() && role == EntryRole ? rows_.at(index.row()) : QVariant();
}

QHash<int, QByteArray> LoadoutModel::roleNames() const
{
    return {{EntryRole, "entry"}};
}

void LoadoutModel::apply(QVariantList rows)
{
    const bool resized = rows.size() != rows_.size();
    const bool sameSlots = !resized && std::equal(rows.cbegin(), rows.cend(), rows_.cbegin(),
        [](const QVariant &left, const QVariant &right) {
            return left.toMap().value("position") == right.toMap().value("position");
        });
    if (!sameSlots) {
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
        if (resized) emit countChanged();
        return;
    }
    for (int i = 0; i < count(); ++i) {
        if (rows_.at(i) != rows.at(i)) {
            rows_[i] = std::move(rows[i]);
            emit dataChanged(index(i), index(i), {EntryRole});
        }
    }
}
