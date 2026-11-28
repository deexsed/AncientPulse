#pragma once

#include "device_link.h"
#include "gsi_server.h"
#include "match_history.h"
#include "steam_config.h"

#include <QVariant>

class TrackerSession final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)
    Q_PROPERTY(QVariantMap match READ match NOTIFY matchChanged)
    Q_PROPERTY(QVariantMap preferences READ preferences NOTIFY preferencesChanged)
    Q_PROPERTY(QVariantList matches READ matches NOTIFY historyChanged)

public:
    explicit TrackerSession(const QString &directory);
    QVariantMap status() const { return status_; }
    QVariantMap match() const { return match_; }
    QVariantMap preferences() const { return preferences_; }
    QVariantList matches() const { return matches_; }

    Q_INVOKABLE void loadPreferences(const QString &recoveryKey);
    Q_INVOKABLE void savePreferences(const QVariantMap &changes, const QString &recoveryKey);
    Q_INVOKABLE void uploadFirmware(const QUrl &file);
    Q_INVOKABLE void refreshHistory();
    Q_INVOKABLE QVariantList timeline(const QString &matchId) const;
    Q_INVOKABLE void setAutostart(bool enabled);

signals:
    void statusChanged();
    void matchChanged();
    void historyChanged();
    void preferencesChanged();

private:
    void installConfig(const QByteArray &token);
    void refreshStatus();
    void acceptSnapshot(const QJsonObject &snapshot, const QByteArray &packet);
    void setOperation(bool ok, const QString &message);

    GsiServer ingress_;
    DeviceLink device_;
    MatchHistory history_;
    SteamConfig steam_;
    QElapsedTimer clock_;
    QVariantMap status_, match_, preferences_;
    QVariantList matches_;
    QByteArray recoveryToken_;
    QString configStatus_, operation_;
    qint64 lastPacket_ = -1;
    int progress_ = -1;
    bool listening_ = false, operationOk_ = true, autostart_ = false;
};
