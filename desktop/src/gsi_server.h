#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QTcpServer>

class GsiServer final : public QObject
{
    Q_OBJECT
public:
    explicit GsiServer(QObject *parent = nullptr);
    bool listen(quint16 port = 8080);
    quint16 serverPort() const;
    void setToken(QByteArray token);
    static QJsonObject snapshotForDevice(const QJsonObject &full);
    static QByteArray withNetWorthEstimate(const QJsonObject &snapshot, const QByteArray &packet, int gold);
    static QByteArray forDevice(const QJsonObject &snapshot, const QByteArray &packet,
                                const QByteArray &deviceToken, int estimatedGold);

signals:
    void snapshotReceived(const QJsonObject &snapshot, const QByteArray &packet);

private:
    void acceptConnections();
    QTcpServer server_;
    QByteArray token_;
    QByteArray objectiveMatch_;
    QJsonArray objectiveEvents_;
};
