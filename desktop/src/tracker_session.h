#pragma once

#include "device_link.h"
#include "gsi_server.h"
#include "loadout_model.h"
#include "match_history.h"
#include "steam_config.h"

#include <QVariant>

class TrackerSession final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)
    Q_PROPERTY(QVariantMap match READ match NOTIFY matchChanged)
    Q_PROPERTY(LoadoutModel *abilities READ abilities CONSTANT)
    Q_PROPERTY(LoadoutModel *items READ items CONSTANT)
    Q_PROPERTY(QVariantList liveEvents READ liveEvents NOTIFY liveEventsChanged)
    Q_PROPERTY(QVariantList trend READ trend NOTIFY trendChanged)
    Q_PROPERTY(QVariantMap preferences READ preferences NOTIFY preferencesChanged)
    Q_PROPERTY(bool setupComplete READ setupComplete NOTIFY setupCompleteChanged)

public:
    explicit TrackerSession(const QString &directory);
    QVariantMap status() const { return status_; }
    QVariantMap match() const { return match_; }
    QVariantMap preferences() const { return preferences_; }
    bool setupComplete() const { return setupComplete_; }
    LoadoutModel *abilities() { return &abilities_; }
    LoadoutModel *items() { return &items_; }
    QVariantList liveEvents() const { return liveEvents_; }
    QVariantList trend() const { return trend_; }

    Q_INVOKABLE void loadPreferences(const QString &recoveryKey);
    Q_INVOKABLE void savePreferences(const QVariantMap &changes, const QString &recoveryKey);
    Q_INVOKABLE void uploadFirmware(const QUrl &file);
    Q_INVOKABLE double historyRevision() const { return double(history_.revision()); }
    Q_INVOKABLE QVariantMap historyPage(const QString &term, const QString &outcome, int days, int page) const;
    Q_INVOKABLE QVariantMap historyDetails(const QString &matchId) const;
    Q_INVOKABLE QVariantList historyComparison(const QString &matchId) const;
    Q_INVOKABLE void copyMatchId(const QString &matchId) const;
    Q_INVOKABLE void exportMatch(const QString &matchId, const QUrl &file);
    Q_INVOKABLE void copyDiagnostics() const;
    Q_INVOKABLE void setAutostart(bool enabled);
    Q_INVOKABLE void configureGsi();
    Q_INVOKABLE void completeSetup();

signals:
    void statusChanged();
    void matchChanged();
    void liveEventsChanged();
    void trendChanged();
    void preferencesChanged();
    void setupCompleteChanged();

private:
    void pairDevice(const QByteArray &token);
    void refreshStatus();
    void acceptSnapshot(const QJsonObject &snapshot, const QByteArray &packet);
    void setOperation(bool ok, const QString &message);
    void updateMatchExtras(const QJsonObject &snapshot, bool playing);
    QVariantList economyTrend(const QJsonObject &map, const QJsonObject &player);

    struct Minute { int firstHits = -1, lastHits = -1, gpm = -1; };

    GsiServer ingress_;
    DeviceLink device_;
    MatchHistory history_;
    SteamConfig steam_;
    QElapsedTimer clock_;
    QVariantMap status_, match_, preferences_;
    QVariantList liveEvents_, trend_;
    LoadoutModel abilities_, items_;
    QMap<int, Minute> minutes_;
    QByteArray localToken_, recoveryToken_;
    QString configStatus_, operation_;
    qint64 lastPacket_ = -1;
    quint64 receivedCount_ = 0;
    int progress_ = -1, trendGeneration_ = 0;
    bool listening_ = false, operationOk_ = true, autostart_ = false;
    bool configReady_ = false, setupComplete_ = false;
};
