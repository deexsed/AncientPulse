#include "gsi_server.h"
#include "icon_atlas.h"
#include "match_history.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QTcpSocket>
#include <QTimer>

namespace {
QByteArray post(quint16 port, const QByteArray &body)
{
    QTcpSocket socket;
    QEventLoop loop;
    QByteArray response;
    QObject::connect(&socket, &QTcpSocket::connected, [&] {
        socket.write("POST /gsi HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: " +
            QByteArray::number(body.size()) + "\r\n\r\n");
        socket.write(body);
    });
    QObject::connect(&socket, &QTcpSocket::readyRead, [&] { response += socket.readAll(); });
    QObject::connect(&socket, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
    QTimer::singleShot(2500, &loop, &QEventLoop::quit);
    socket.connectToHost(QHostAddress::LocalHost, port);
    loop.exec();
    return response;
}

int checkNetWorth()
{
    MatchHistory history(":memory:");
    if (!history.isOpen()) return 21;
    const QJsonObject empty{{"name", "empty"}};
    QJsonObject items{{"slot0", empty}, {"slot1", empty}, {"slot2", empty}, {"slot3", empty},
                      {"slot6", empty}, {"stash0", empty}, {"teleport0", empty}};
    QJsonObject player{{"gold", 3000}, {"deaths", 0}};
    QJsonObject hero{{"name", "npc_dota_hero_axe"}, {"alive", true}, {"buyback_cooldown", 0}};
    QJsonObject map{{"matchid", "8400526602"}, {"game_state", "DOTA_GAMERULES_STATE_GAME_IN_PROGRESS"}};
    qint64 now = 100;
    const auto sample = [&](int expected, bool estimated = true) {
        map.insert("clock_time", int(now / 1000));
        history.accept({{"map", map}, {"player", player}, {"hero", hero}, {"items", items}}, now);
        now += 600;
        auto result = history.netWorth();
        return result.gold == expected && result.estimated == estimated;
    };

    if (!sample(3000)) return 22;
    items.insert("slot0", QJsonObject{{"name", "item_blink"}});
    player.insert("gold", 750);
    if (!sample(3000)) return 23;
    items.insert("slot1", QJsonObject{{"name", "item_tango"}, {"item_charges", 3}});
    player.insert("gold", 660);
    if (!sample(3000)) return 24;
    items.insert("slot1", QJsonObject{{"name", "item_tango"}, {"item_charges", 2}});
    if (!sample(2970)) return 25;

    // An inventory-to-stash move cannot explain the gold loss from death.
    items.insert("stash0", items.value("slot0"));
    items.insert("slot0", empty);
    items.insert("teleport0", QJsonObject{{"name", "item_tpscroll"}, {"item_charges", 1}});
    player.insert("gold", 500);
    player.insert("deaths", 1);
    hero.insert("alive", false);
    if (!sample(2810)) return 26;
    hero.insert("alive", true);
    if (!sample(2810)) return 27;

    items.insert("slot2", QJsonObject{{"name", "item_magic_wand"}, {"item_charges", 2}});
    player.insert("gold", 300);
    if (!sample(2810)) return 28;
    items.insert("slot2", QJsonObject{{"name", "item_magic_wand"}, {"item_charges", 0}});
    items.insert("slot1", empty);
    if (!sample(2750)) return 29;

    items.insert("slot0", QJsonObject{{"name", "item_branches"}});
    items.insert("slot3", QJsonObject{{"name", "item_circlet"}});
    player.insert("gold", 150);
    if (!sample(2600)) return 30;
    items.insert("slot6", QJsonObject{{"name", "item_faerie_fire"}});
    hero.insert("buyback_cooldown", 480);
    player.insert("gold", 100);
    if (!sample(2550)) return 31;
    player.insert("net_worth", 0);
    if (!sample(0, false)) return 32;
    player.remove("net_worth");
    map.insert("game_state", "DOTA_GAMERULES_STATE_POST_GAME");
    if (!sample(2550)) return 33;
    const auto matches = history.matches();
    if (matches.size() != 1 || matches.front().net.gold != 2550 || !matches.front().net.estimated) return 34;
    map.insert("matchid", "8400526603");
    map.insert("game_state", "DOTA_GAMERULES_STATE_GAME_IN_PROGRESS");
    if (!sample(100)) return 35;
    items = {};
    if (!sample(-1, false)) return 36;
    return 0;
}
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    if (app.arguments() == QStringList{app.arguments().first(), "--economy-only"}) return checkNetWorth();
    if (argc != 3) return 1;
    QFile fixture(app.arguments().at(1));
    if (!fixture.open(QIODevice::ReadOnly)) return 2;
    const auto original = QJsonDocument::fromJson(fixture.readAll()).object();
    const auto packet = GsiServer::snapshotForDevice(original);
    if (packet.contains("previously") || packet.value("items") != original.value("items")) return 3;
    QJsonObject observer = original;
    observer.insert("player", QJsonObject{{"activity", "spectating"}});
    if (GsiServer::snapshotForDevice(observer).contains("hero")) return 4;

    GsiServer server;
    server.setToken("GSIstatExampleToken");
    if (!server.listen(0)) return 5;
    int received = 0;
    QObject::connect(&server, &GsiServer::snapshotReceived, [&](const QJsonObject &snapshot) {
        if (snapshot == packet) ++received;
    });
    if (!post(server.serverPort(), "{}").startsWith("HTTP/1.1 403") || received) return 6;
    if (!post(server.serverPort(), QJsonDocument(original).toJson()).startsWith("HTTP/1.1 200") || received != 1) return 7;

    MatchHistory history(":memory:");
    if (!history.isOpen()) return 8;
    history.accept(packet, 100);
    if (history.matches().size() != 1 || !history.events("8400526601").isEmpty()) return 9;
    QJsonObject next = packet;
    auto items = packet.value("items").toObject();
    const auto first = items.value("slot0"), second = items.value("slot1");
    items.insert("slot0", second);
    items.insert("slot1", first);
    next.insert("items", items);
    history.accept(next, 750);
    if (!history.events("8400526601").isEmpty()) return 10;
    items.insert("slot4", QJsonObject{{"name", "item_magic_wand"}});
    next.insert("items", items);
    history.accept(next, 1400);
    const auto events = history.events("8400526601");
    if (events.size() != 1 || events.first().detail != "magic_wand" ||
        history.firstObserved("magic_wand") != 1275 || history.liveEvents().size() != 1) return 11;

    auto demoMap = next.value("map").toObject();
    demoMap.insert("matchid", "0");
    next.insert("map", demoMap);
    history.accept(next, 2000);
    if (history.matches().size() != 1 || !history.liveEvents().isEmpty()) return 12;
    auto player = next.value("player").toObject();
    player.insert("kills", 8);
    next.insert("player", player);
    history.accept(next, 2600);
    if (history.liveEvents().size() != 1 || history.liveEvents().first().kind != "kills" || history.matches().size() != 1) return 13;
    auto hero = next.value("hero").toObject();
    hero.insert("health", 180);
    next.insert("hero", hero);
    items = next.value("items").toObject();
    items.insert("slot0", QJsonObject{{"name", "item_black_king_bar"}, {"cooldown", 7}});
    next.insert("items", items);
    history.accept(next, 3100);
    if (history.liveEvents().size() != 3 || history.liveEvents().at(1).kind != "low_hp") return 16;
    items.insert("slot0", QJsonObject{{"name", "item_black_king_bar"}, {"cooldown", 0}});
    next.insert("items", items);
    history.accept(next, 3600);
    history.accept(next, 4100);
    if (history.liveEvents().size() != 4 || history.liveEvents().first().kind != "item_ready") return 17;

    QFile atlasFile(app.arguments().at(2));
    if (!atlasFile.open(QIODevice::ReadOnly)) return 14;
    const QByteArray atlas = atlasFile.readAll();
    const auto *data = reinterpret_cast<const uint8_t *>(atlas.constData());
    icon_t icon{};
    if (!icon_atlas_find(data, size_t(atlas.size()), icon_id("npc_dota_hero_axe"), &icon) ||
        icon.width != 64 || icon.height != 48 || !icon.title_length ||
        icon_atlas_find(data, 24, icon_id("npc_dota_hero_axe"), &icon) ||
        !icon_atlas_find(data, size_t(atlas.size()), icon_id("item_blink"), &icon)) return 15;
    return 0;
}
