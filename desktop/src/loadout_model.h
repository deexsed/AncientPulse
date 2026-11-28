#pragma once

#include <QAbstractListModel>
#include <QVariant>

class LoadoutModel final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    int count() const { return int(rows_.size()); }
    int rowCount(const QModelIndex &parent) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void apply(QVariantList rows);

signals:
    void countChanged();

private:
    enum { EntryRole = Qt::UserRole + 1 };
    QVariantList rows_;
};
