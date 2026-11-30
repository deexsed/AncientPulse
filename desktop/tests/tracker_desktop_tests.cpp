#include "gsi_server.h"
#include "icon_atlas.h"
#include "match_history.h"
#include "steam_config.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QTcpSocket>
#include <QTemporaryDir>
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

int checkNetWorthPacket()
{
    const auto encode = [](const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); };
    QJsonObject incoming{{"player", QJsonObject{{"gold", 1830}, {"net_worth_estimate", 999999}}}};
    const auto snapshot = GsiServer::snapshotForDevice(incoming);
    auto player = snapshot.value("player").toObject();
    if (player.contains("net_worth_estimate")) return 60;
    player.insert("net_worth_estimate", 11640);
    const auto enriched = GsiServer::withNetWorthEstimate(snapshot, encode(snapshot), 11640);
    if (QJsonDocument::fromJson(enriched).object() != QJsonObject{{"player", player}}) return 61;
    if (GsiServer::withNetWorthEstimate(snapshot, encode(snapshot), -1) != encode(snapshot)) return 62;

    player.remove("net_worth_estimate");
    player.insert("net_worth", 13000);
    const QJsonObject exact{{"player", player}};
    if (GsiServer::withNetWorthEstimate(exact, encode(exact), 11640) != encode(exact)) return 63;

    auto large = snapshot;
    large.insert("hero", QJsonObject{{"name", QString(16000, 'x')}});
    const auto padding = 16 * 1024 - encode(large).size();
    large.insert("hero", QJsonObject{{"name", QString(16000 + padding, 'x')}});
    const auto wire = encode(large);
    if (wire.size() != 16 * 1024 || GsiServer::withNetWorthEstimate(large, wire, 11640) != wire) return 64;
    return 0;
}

int checkSetup(const QString &temp)
{
    if (!QDir().mkpath(temp)) return 90;
    QTemporaryDir directory(QDir(temp).filePath("first-run-XXXXXX"));
    if (!directory.isValid()) return 90;
    SteamConfig config{directory.filePath("gamestate_integration_ancient_pulse.cfg"), {}, {}};
    const QByteArray localToken = QByteArray(64, 'a');
    const QByteArray deviceToken = QByteArray(64, 'b');
    QString error;
    bool changed = false;
    if (!config.install(localToken, &changed, &error) || !changed) return 91;
    QFile file(config.path);
    if (!file.open(QIODevice::ReadOnly)) return 92;
    const auto content = file.readAll();
    file.close();
    if (!content.contains(localToken) || !content.contains("http://127.0.0.1:8080/gsi") ||
        content.contains("REPLACE_WITH_YOUR_GSI_TOKEN")) return 92;
    if (!config.install(localToken, &changed, &error) || changed) return 93;

    const auto encode = [](const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); };
    const auto snapshotFor = [](const QByteArray &token) {
        return QJsonObject{{"auth", QJsonObject{{"token", QString::fromLatin1(token)}}},
                           {"player", QJsonObject{{"gold", 100}}}};
    };
    GsiServer server;
    server.setToken(config.token);
    if (!server.listen(0)) return 94;
    QJsonObject accepted;
    QByteArray packet;
    QObject::connect(&server, &GsiServer::snapshotReceived, [&](const QJsonObject &snapshot, const QByteArray &wire) {
        accepted = snapshot;
        packet = wire;
    });
    if (!post(server.serverPort(), encode(snapshotFor(deviceToken))).startsWith("HTTP/1.1 403") ||
        !accepted.isEmpty()) return 95;
    if (!post(server.serverPort(), encode(snapshotFor(localToken))).startsWith("HTTP/1.1 200") ||
        accepted != snapshotFor(localToken)) return 96;
    if (!GsiServer::forDevice(accepted, packet, {}, 200).isEmpty()) return 97;
    if (GsiServer::forDevice(accepted, packet, localToken, -1) != packet) return 98;

    auto expected = snapshotFor(deviceToken);
    expected.insert("player", QJsonObject{{"gold", 100}, {"net_worth_estimate", 200}});
    if (GsiServer::forDevice(accepted, packet, deviceToken, 200) != encode(expected)) return 99;

    auto large = snapshotFor(QByteArray(16, 'a'));
    large.insert("events", QJsonArray{QJsonObject{{"event_type", "roshan_killed"}, {"game_time", 350}}});
    large.insert("hero", QJsonObject{{"name", QString(16000, 'x')}});
    const auto padding = 16 * 1024 - encode(large).size();
    large.insert("hero", QJsonObject{{"name", QString(16000 + padding, 'x')}});
    const auto bounded = GsiServer::forDevice(large, encode(large), deviceToken, -1);
    if (bounded.isEmpty() || bounded.size() > 16 * 1024 || bounded.contains("roshan_killed")) return 100;
    return 0;
}

int checkObjectivePacket(const QString &temp)
{
    if (!QDir().mkpath(temp)) return 71;
    QTemporaryDir directory(QDir(temp).filePath("objectives-XXXXXX"));
    if (!directory.isValid()) return 71;
    const auto path = directory.filePath("gamestate_integration_ancient_pulse.cfg");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return 72;
    file.write("\"Probe\"\n{\n\"uri\" \"old\"\n\"auth\" { \"token\" \"GSIstatExampleToken\" }\n"
               "\"data\" { \"map\" \"1\" \"events\" \"0\" }\n}\n");
    file.close();
    SteamConfig config{path, {}, {}};
    QString error;
    bool changed = false;
    if (!config.install("GSIstatExampleToken", &changed, &error) || !changed) return 73;
    if (!file.open(QIODevice::ReadOnly) || !file.readAll().contains("\"events\" \"1\"")) return 74;
    file.close();
    if (!config.install("GSIstatExampleToken", &changed, &error) || changed) return 75;
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 76;
    file.write("\"Probe\"\n{\n\"uri\" \"old\"\n\"auth\" { \"token\" \"GSIstatExampleToken\" }\n"
               "\"data\"\n{\n\"map\" \"1\"\n}\n}\n");
    file.close();
    if (!config.install("GSIstatExampleToken", &changed, &error) || !changed) return 77;
    if (!file.open(QIODevice::ReadOnly) || !file.readAll().contains("\"events\"    \"1\"")) return 78;
    file.close();

    const QJsonObject roshan{{"game_time", 350}, {"event_type", "roshan_killed"}};
    const QJsonObject aegis{{"game_time", 355}, {"event_type", "aegis_picked_up"}};
    const QJsonObject generic{{"game_time", 360}, {"event_type", "generic_event"},
        {"data", "{\"type\":\"CHAT_MESSAGE_MINIBOSS_KILL\"}"}};
    const QJsonObject chat{{"game_time", 360}, {"event_type", "chat_message"}, {"message", "private"}};
    const auto snapshot = GsiServer::snapshotForDevice({{"events", QJsonArray{chat, aegis, generic, roshan, roshan}}});
    const QJsonObject tormentor{{"game_time", 360}, {"event_type", "tormentor_killed"}};
    return snapshot.value("events").toArray() == QJsonArray{roshan, aegis, tormentor} ? 0 : 79;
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
    if (!sample(2750)) return 30;
    items.insert("slot6", QJsonObject{{"name", "item_faerie_fire"}});
    hero.insert("buyback_cooldown", 480);
    player.insert("gold", 100);
    if (!sample(2700)) return 31;
    player.insert("net_worth", 0);
    if (!sample(0, false)) return 32;
    player.remove("net_worth");
    map.insert("game_state", "DOTA_GAMERULES_STATE_POST_GAME");
    if (!sample(2700)) return 33;
    const auto matches = history.matches();
    if (matches.size() != 1 || matches.front().net.gold != 2700 || !matches.front().net.estimated) return 34;
    map.insert("matchid", "8400526603");
    map.insert("game_state", "DOTA_GAMERULES_STATE_GAME_IN_PROGRESS");
    if (!sample(100)) return 35;
    items = {};
    if (!sample(-1, false)) return 36;
    return 0;
}

int checkNetWorthObservations(const QString &temp)
{
    if (!QDir().mkpath(temp)) return 40;
    QTemporaryDir directory(QDir(temp).filePath("net-worth-XXXXXX"));
    if (!directory.isValid()) return 40;
    const auto file = directory.filePath("matches.sqlite");
    const QJsonObject empty{{"name", "empty"}};
    const auto item = [](const char *name) { return QJsonObject{{"name", name}}; };
    const QJsonObject boots = item("item_boots"), stick = item("item_magic_stick"), upgrade = item("item_upgrade_probe");
    QJsonObject items{{"slot0", empty}, {"slot1", empty}, {"slot2", empty}, {"slot3", empty},
                      {"neutral0", item("item_test_neutral")}};
    QJsonObject map{{"matchid", "8400526604"}, {"game_state", "DOTA_GAMERULES_STATE_GAME_IN_PROGRESS"}};
    QJsonObject hero{{"name", "npc_dota_hero_axe"}, {"alive", true}, {"buyback_cooldown", 0}};
    int gold = 1500;
    const auto sample = [&](MatchHistory &history, int at, int worth, int priced, int visible) {
        map.insert("clock_time", at / 1000);
        history.accept({{"map", map}, {"hero", hero}, {"player", QJsonObject{{"gold", gold}, {"deaths", 0}}},
                        {"items", items}}, at);
        const auto net = history.netWorth();
        return net.estimated && net.gold == worth && net.pricedSlots == priced && net.visibleSlots == visible;
    };
    {
        MatchHistory history(file);
        if (!history.isOpen() || !sample(history, 100, 1500, 0, 0)) return 41;
        gold = 1040;
        if (!sample(history, 600, 1040, 0, 0)) return 42;
        items.insert("slot0", boots);
        gold += 5;
        if (!sample(history, 1200, 1505, 1, 1)) return 43;
        items.insert("slot1", stick);
        if (!sample(history, 1800, 1505, 1, 2)) return 44;
        gold = 845;
        if (!sample(history, 2400, 1505, 2, 2)) return 45;

        items.insert("slot0", upgrade);
        items.insert("slot1", empty);
        if (!sample(history, 3000, 845, 0, 1) || !sample(history, 5600, 1505, 1, 1)) return 46;
        items.insert("slot0", empty);
        if (!sample(history, 6000, 845, 0, 0)) return 47;
        items.insert("slot0", item("item_probe_a"));
        items.insert("slot1", item("item_probe_b"));
        if (!sample(history, 6200, 845, 0, 2) || !sample(history, 8800, 1505, 2, 2)) return 47;
    }
    {
        MatchHistory history(file);
        if (!history.isOpen() || !sample(history, 9100, 1505, 2, 2)) return 48;
        items.insert("slot1", empty);
        gold = 900;
        if (!sample(history, 9700, 900, 0, 1)) return 49;
        items.insert("slot1", item("item_probe_b"));
        if (!sample(history, 10300, 900, 0, 2)) return 50;
        items.insert("slot1", empty);
        items.insert("slot0", empty);
        if (!sample(history, 10900, 900, 0, 0)) return 51;

        gold = 500;
        items.insert("slot2", boots);
        if (!sample(history, 11500, 960, 1, 1)) return 52;
        gold = 0;
        items.insert("slot3", boots);
        if (!sample(history, 12100, 1000, 2, 2)) return 53;
        gold = 40;
        if (!sample(history, 12700, 1040, 2, 2)) return 54;
        gold = 10;
        if (!sample(history, 13300, 1010, 2, 2)) return 55;
        items.insert("slot0", item("item_free_probe"));
        if (!sample(history, 16000, 1010, 2, 3)) return 56; // The older charge expired.
        map.insert("matchid", "8400526605");
        if (!sample(history, 16600, 10, 0, 3)) return 57;
    }
    return 0;
}
int checkHistory(const QString &root)
{
    if (!QDir().mkpath(root)) return 80;
    QTemporaryDir temporary(QDir(root).filePath("history-XXXXXX"));
    if (!temporary.isValid()) return 80;
    const auto path = temporary.filePath("matches.sqlite");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", "legacy-history");
        db.setDatabaseName(path);
        if (!db.open()) return 81;
        QSqlQuery query(db);
        if (!query.exec("CREATE TABLE matches(id TEXT PRIMARY KEY, updated INTEGER NOT NULL, hero TEXT,"
                        "result TEXT, duration INTEGER, kills INTEGER, deaths INTEGER, assists INTEGER, gpm INTEGER, net INTEGER)") ||
            !query.exec("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<160) "
                        "INSERT INTO matches SELECT i,1000+i,'npc_dota_hero_axe',"
                        "CASE WHEN i%2=0 THEN 'win' END,600,1,2,3,400,5000 FROM n") ||
            !query.exec("CREATE TABLE events(seq INTEGER PRIMARY KEY, match_id TEXT NOT NULL,"
                        "clock INTEGER NOT NULL, kind TEXT NOT NULL, detail TEXT NOT NULL)") ||
            !query.exec("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<525) "
                        "INSERT INTO events SELECT i,'1',i,'deaths','+1' FROM n")) return 82;
    }
    QSqlDatabase::removeDatabase("legacy-history");

    MatchHistory history(path);
    if (!history.isOpen()) return 83;
    const MatchHistory::Filter allAxe{"AXE", {}, 0};
    const auto stats = history.summary(allAxe);
    const auto oldest = history.matches(allAxe, 40, 120);
    const auto one = history.match("1");
    if (stats.count != 160 || stats.wins != 80 || stats.losses != 0 || stats.averageGpm != 400 ||
        oldest.size() != 40 || oldest.last().id != "1" || !one || one->firstSeen.isValid() ||
        !history.samples("1").isEmpty()) return 84;
    if (history.summary({"axe", "unknown", 1100}).count != 30 ||
        history.summary({"160", "win", 1160}).count != 1) return 85;
    bool ok = false;
    const auto events = history.events("1", &ok);
    if (!ok || events.size() != 525 || events.last().clock != 525) return 86;

    const auto record = [&](const QString &id, int lastHits, int minuteGap, int itemAt) {
        QJsonObject map{{"matchid", id}, {"game_state", "DOTA_GAMERULES_STATE_GAME_IN_PROGRESS"}};
        const QJsonObject hero{{"name", "npc_dota_hero_axe"}};
        QJsonObject player{{"team_name", "radiant"}, {"gpm", 500}, {"net_worth", 4567}, {"last_hits", lastHits}};
        QJsonObject items{{"slot0", QJsonObject{{"name", "item_empty"}}}};
        const QJsonArray objectives{QJsonObject{{"event_type", "roshan_killed"}, {"game_time", 142}}};
        const auto accept = [&](int clock, qint64 tick, bool objectivesReady) {
            map.insert("clock_time", clock);
            map.insert("game_time", clock + 70);
            history.accept({{"map", map}, {"player", player}, {"hero", hero}, {"items", items},
                {"events", objectivesReady ? objectives : QJsonArray{}}}, tick);
        };
        for (int minute = 0; minute <= 10; ++minute) {
            if (minute == minuteGap) continue;
            accept(minute * 60, minute * 1000 + 1, minute >= 2);
            if (minute == itemAt / 60) {
                items.insert("slot0", QJsonObject{{"name", "item_blink"}});
                accept(itemAt, minute * 1000 + 10, true);
            }
        }
        map.insert("game_state", "DOTA_GAMERULES_STATE_POST_GAME");
        map.insert("win_team", "radiant");
        accept(610, 11000, true);
    };
    record("301", 42, -1, 122);
    record("302", 46, -1, 185);
    record("303", 48, 1, 129);
    const auto current = history.match("301");
    if (!current || !current->firstSeen.isValid() || current->result != "win") return 87;
    const auto samples = history.samples("301");
    const auto moments = history.events("301");
    if (samples.size() != 11 || samples.last().clock != 600 || samples.last().hits != 42 ||
        moments.size() != 3 || moments.first().kind != "roshan_killed" || moments.first().clock != 72 ||
        moments.last().kind != "finish") return 88;
    const auto comparisons = history.benchmarks(*current);
    if (comparisons.size() != 2 || comparisons[0].count != 2 || comparisons[0].median != 47 ||
        comparisons[1].item != "blink" || comparisons[1].count != 1 || comparisons[1].median != 185) return 89;
    return 0;
}

}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    if (argc == 3 && app.arguments().at(1) == "--history-only") return checkHistory(app.arguments().at(2));
    if (argc == 3 && app.arguments().at(1) == "--setup-only") return checkSetup(app.arguments().at(2));
    if (argc == 3 && app.arguments().at(1) == "--objectives-only") return checkObjectivePacket(app.arguments().at(2));
    if (argc == 3 && app.arguments().at(1) == "--economy-only") {
        if (const int result = checkNetWorthPacket()) return result;
        const int result = checkNetWorth();
        return result != 0 ? result : checkNetWorthObservations(app.arguments().at(2));
    }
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
