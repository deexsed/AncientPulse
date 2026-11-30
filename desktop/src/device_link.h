#pragma once

#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QSerialPort>
#include <QTimer>
#include <QUdpSocket>

class DeviceLink final : public QObject
{
    Q_OBJECT
public:
    explicit DeviceLink(QObject *parent = nullptr);
    void setToken(const QByteArray &token);
    const QByteArray &token() const { return token_; }
    void submit(QByteArray packet);
    QString status() const;
    QString selectedChannel() const;
    QString address() const;
    QString lastChannel() const { return lastChannel_; }
    qint64 lastDeliveredAge() const;
    quint64 deliveredCount() const { return deliveredCount_; }
    void settings(const QJsonObject &changes, const QByteArray &recoveryKey = {});
    void uploadFirmware(const QString &file);

signals:
    void claimed(const QByteArray &token);
    void changed();
    void settingsLoaded(const QJsonObject &settings);
    void operationFinished(bool ok, const QString &message);
    void uploadProgress(int percent);

private:
    enum class Job { Idle, Claim, Send, ReadSettings, SaveSettings };
    void tick();
    void retryUsb();
    void discover();
    void readDiscovery();
    void readSerial();
    void sendSerial(Job job, const QByteArray &data);
    void serialFailed();
    void pump();
    void wifiData();
    void recordDelivery(const QString &channel);
    bool wifiReady() const;

    QElapsedTimer clock_;
    QTimer cadence_, serialTimeout_;
    QSerialPort serial_;
    QUdpSocket udp_;
    QNetworkAccessManager network_;
    QByteArray token_, usbToken_, challenge_, pending_, inFlight_, receive_;
    QHostAddress wifi_, hint_;
    qint64 nextProbe_ = 0, nextUsb_ = 0, wifiSeen_ = -20000, delivered_ = -1, snapshotAt_ = -1;
    quint64 deliveredCount_ = 0;
    Job serialJob_ = Job::Idle, queuedJob_ = Job::Idle;
    QByteArray queued_;
    QString lastChannel_;
    bool networkBusy_ = false, discoveryEnabled_ = true;
};
