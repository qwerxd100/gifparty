// Two clients whose clocks differ by 700 ms must start the same link at the same real moment.
#include "../library.h"
#include "../net.h"
#include "../signature.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QThread>
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static void spin(int ms) {
    QEventLoop l;
    QTimer::singleShot(ms, &l, &QEventLoop::quit);
    l.exec();
}

static int testSignature() { // made with openssl
    const QByteArray key = QByteArray::fromBase64("orkGJ/IDM5OGZsSsDzDWjU1QQI41yichgSVwcrUmx9zeMNoRi29oObK/XUGOJcy1qa50g7JWQSTCAqTF9eYVQCOKr2cxQ9Z/bE4VwEsiRsPQ59Xc7wJFRrmVpCBbhQ1+z38l2TjXz5vW1F3R1v1H0V1F9P2hN5VOh9YNJTJnB3SyYGrJRRM0Sx3FqhZHB3L+w3cbyJmtTgBslel6AJ9gCXkjT53X+LV12xLx2rRiEg3XuGkCYCyJYh20T5mr6RwFKvw/UJHz+3IaoSVfZg5GB+8LsNNJ/ovY3HfBh/8qNe53UatcAyVNKMtoU/0AviereX6lLDI8NpPeY99zCbIh1Q==");
    const QByteArray good = QByteArray::fromBase64("l3cWuQZSagBSuytHQDVod9vCse0xPdhueOm68uctxI4efKeXbfi39FGx3IMVtw+cZNzKb+KVWDzSGaJ0KK3HYZXcfDvBArbaAXdh29+mqbxTfe6/7+pSG4CPi0TbGHgE5YHfzlLOOZjnSyVGVNrEZFnz4j2OX3lu5WLwqB2pVBoYrr9PML1lW2PbKz4icS4j/NbQAsFaNRb267x3VIaAEvtBh2OG9RV4HjNnXEwCLRubIVwKQQP70fnX6uDwmWzk9IAt02GsS4A1I8vMfa9YfCQVo6YLN4PjG7O3aIlchH3TP5m9SbpD6FxlhEmrf5sgxMv5N9GJM0iUEpsLvQ+Q8Q==");
    CHECK(Signature::genuine("v1.2.3 a.exe sha256:00", good, key));
    CHECK(!Signature::genuine("v1.2.4 a.exe sha256:00", good, key)); // an old signature does not fit a new version
    CHECK(!Signature::genuine("v1.2.3 a.exe sha256:00", good, QByteArray::fromBase64(Signature::ReleaseKey)));
    for (const QByteArray &bad : {QByteArray(), QByteArray(256, 0), QByteArray(255, 0) + '\1', key, good.chopped(1), good + good}) CHECK(!Signature::genuine("v1.2.3 a.exe sha256:00", bad, key));
    for (int i = 0; i < good.size(); i += 51) {
        QByteArray bad = good;
        bad[i] = char(bad[i] ^ 1);
        CHECK(!Signature::genuine("v1.2.3 a.exe sha256:00", bad, key));
    }
    return 0;
}

static int testLibrary() {
    QTemporaryDir tmp;
    {
        Library l(tmp.path());
        l.folders << "Мемы";
        l.keep({"https://a/fav.gif", "Fav", "gif"}).fav = true;
        l.keep({"https://a/dir.mp3", "Dir", "sound"}).folder = "Мемы";
        for (int i = 0; i < Library::MaxRecent + 20; ++i) l.markPlayed({QString("https://a/%1.gif").arg(i), "", "gif"});
        CHECK(l.view("recent").size() == Library::MaxRecent);
        CHECK(l.save());
    }
    // Pictures and copies that belong to no card go at the next start.
    QImage img(4, 4, QImage::Format_RGB32);
    img.fill(Qt::red);
    {
        const Library l(tmp.path());
        l.saveThumb("https://a/fav.gif", img);
        l.saveThumb("https://friend/x.gif", img);
        CHECK(!l.keepFile("abc", "png").isEmpty());
    }
    Library l(tmp.path());
    CHECK(QFile::exists(l.thumbFile("https://a/fav.gif")) && QDir(tmp.filePath("thumbs")).entryList(QDir::Files).size() == 1);
    CHECK(QDir(tmp.filePath("files")).entryList(QDir::Files).isEmpty());
    CHECK(l.view("recent").size() == Library::MaxRecent);
    CHECK(l.view("fav").size() == 1 && l.view("sounds").size() == 1 && l.view("folder:Мемы").size() == 1);
    l.removeFolder("Мемы");
    CHECK(!l.find("https://a/dir.mp3")); // it was only kept by the folder
    CHECK(l.find("https://a/fav.gif"));
    // A damaged file is set aside, not overwritten.
    QFile f(tmp.filePath("library.json"));
    CHECK(f.open(QIODevice::WriteOnly) && f.write("{broken") > 0);
    f.close();
    Library fresh(tmp.path());
    CHECK(fresh.cards.isEmpty() && QDir(tmp.path()).entryList({"library.json.broken-*"}).size() == 1);
    return 0;
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    CHECK(urlAllowed(QUrl("https://a.b/c.gif")));
    CHECK(!urlAllowed(QUrl("http://192.168.1.1/")));
    CHECK(!urlAllowed(QUrl("file:///etc/passwd")));

    CHECK(testSignature() == 0);
    CHECK(testLibrary() == 0);

    // Entrances end with the GIF standing still in its place; the one that wanders starts from its place and stays on the screen.
    const QRectF spot(700, 400, 400, 300);
    for (int e = 0; e < Effect::Count; ++e) {
        const auto p = Effect::pose(e, Effect::EntrySeconds, spot, {1920, 1080});
        if (!Effect::lasts(e)) CHECK(p.shift.manhattanLength() < 0.01 && p.scale == 1 && p.angle == 0 && p.opacity == 1);
        for (double s = 0; s < 5; s += 0.01) CHECK(Effect::pose(e, s, spot, {1920, 1080}).scale < 1.125); // the room Overlay leaves
    }
    for (int e : {Effect::Fly, Effect::Drop}) CHECK(!spot.translated(Effect::pose(e, 0, spot, {1920, 1080}).shift).intersects(QRectF(0, 0, 1920, 1080)));
    CHECK((Effect::bounce({0.3, 1}, 0) - QPointF(0.3, 1)).manhattanLength() < 1e-9);
    for (double s = 0; s < 60; s += 0.1) CHECK(QRectF(0, 0, 1, 1).contains(Effect::bounce({0.3, 1}, s)));

    Server server;
    CHECK(server.listen(0));
    const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));

    Client a;
    QThread::msleep(700);
    Client b, other;
    CHECK(a.now() - b.now() >= 700);

    QElapsedTimer real;
    real.start();
    qint64 startA = 0, startB = 0, readyB = 0;
    int peers = 0, prepares = 0;
    bool leaked = false;
    a.onPeers = [&](int n) { peers = n; };
    a.onPrepare = [&](const Play &p) { ++prepares; if (p.mine && p.look.size == 2) a.ready(p.id); };
    b.onPrepare = [&](const Play &p) { // slow download
        QTimer::singleShot(400, &app, [&, id = p.id] { readyB = real.elapsed(); b.ready(id); });
    };
    a.onStart = [&](int, qint64 at) { startA = real.elapsed() + at - a.now(); };
    b.onStart = [&](int, qint64 at) { startB = real.elapsed() + at - b.now(); };
    other.onPrepare = [&](const Play &) { leaked = true; };

    a.open(url, "room");
    b.open(url, "room");
    other.open(url, "elsewhere");
    spin(500);
    CHECK(peers == 2);

    a.play(QUrl("https://example.com/x.gif"), "x", {false, 2});
    a.play(QUrl("https://example.com/y.gif"), "y", {false, 2}); // over the rate limit
    spin(1200);
    CHECK(prepares == 1);
    CHECK(!leaked);
    CHECK(startA > 0 && startB > 0);
    CHECK(startA >= readyB); // waited for the slow one
    CHECK(qAbs(startA - startB) <= 50); // of 700, with room for a busy machine

    // A sent file arrives intact; a client that failed does not hold the other one back.
    const QByteArray file(3'000'000, 'z');
    QByteArray got;
    bool mine = true;
    startA = 0;
    a.onPrepare = [&](const Play &p) { a.ready(p.id); };
    b.onPrepare = [&](const Play &p) { got = p.bytes; mine = p.mine; b.ready(p.id, false); };
    a.sendFile(file, "z.gif", {});
    spin(1000);
    CHECK(got == file && !mine);
    CHECK(startA > 0);

    // Only the sender moves a GIF or takes it away; its own screen already shows that.
    spin(300); // over the rate limit otherwise
    int effect = 0;
    int id = 0, moved = 0, movedA = 0, stopped = 0;
    QPointF at;
    a.onPrepare = [&](const Play &p) { id = p.id; a.ready(p.id); };
    b.onPrepare = [&](const Play &p) { effect = p.look.effect; b.ready(p.id); };
    a.onMove = [&](int, QPointF) { ++movedA; };
    b.onMove = [&](int i, QPointF p) { if (i == id) { ++moved; at = p; } };
    b.onStop = [&](int i) { if (i == id) ++stopped; };
    Look shakes;
    shakes.effect = Effect::Shake;
    a.play(QUrl("https://example.com/m.gif"), "m", shakes);
    spin(600);
    CHECK(id && effect == Effect::Shake);
    b.move(id, {0.1, 0.1});
    b.stop(id);
    bool held = false;
    qint64 moment = -1;
    int seeks = 0;
    a.onSeek = [&](int, bool, qint64) { ++seeks; };
    b.onSeek = [&](int i, bool p, qint64 ms) { if (i == id) { ++seeks; held = p; moment = ms; } };
    b.seek(id, true, 5); // not b's
    a.seek(id, true, 1234);
    spin(100);
    CHECK(seeks == 1 && held && moment == 1234);
    a.seek(id, false, -7);
    spin(100);
    CHECK(seeks == 2 && !held && moment == 0);
    a.move(id, {0.25, 7});
    spin(200);
    CHECK(moved == 1 && movedA == 0 && stopped == 0 && at == QPointF(0.25, 1));
    for (int i = 0; i < 500; ++i) a.move(id, {0.5, 0.5});
    spin(300);
    CHECK(moved <= 2 * Server::MaxMovesPerSecond + 1);
    a.stop(id);
    spin(100);
    CHECK(stopped == 1);
    spin(500);
    {
        Client gone; // leaves without a word
        gone.onPrepare = [&](const Play &p) { id = p.id; gone.ready(p.id); };
        a.onPrepare = [&](const Play &p) { a.ready(p.id); };
        gone.open(url, "room");
        spin(300);
        gone.play(QUrl("https://example.com/g.gif"), "g", {});
        spin(300);
    }
    spin(300);
    CHECK(stopped == 2);

    // An effect from a newer or a broken program stays within what is known here.
    shakes.effect = 1000;
    a.play(QUrl("https://example.com/n.gif"), "n", shakes);
    spin(1200);
    CHECK(effect == Effect::Count - 1);

    // A GIF for one friend reaches only that friend.
    Client c3;
    int gotB = 0, got3 = 0, gotA = 0;
    a.onPrepare = [&](const Play &p) { ++gotA; a.ready(p.id); };
    b.onPrepare = [&](const Play &p) { ++gotB; b.ready(p.id); };
    QString from;
    c3.onPrepare = [&](const Play &p) { ++got3; from = p.from; c3.ready(p.id); };
    a.me.name = " Аня\n";
    a.introduce();
    c3.me = {0, "  Third\n" + QString(100, 'x'), {1920, 1080}};
    c3.open(url, "room");
    spin(1000);
    CHECK(a.others.size() == 2 && a.others[1].name.size() == 24 && a.others[1].name.startsWith("Third x") && a.others[1].screen == QSize(1920, 1080));
    Look one;
    one.to = a.others[1].id;
    a.play(QUrl("https://example.com/one.gif"), "one", one);
    spin(1200);
    CHECK(gotA == 1 && gotB == 0 && got3 == 1 && from == "Аня");
    one.to = 99999; // already gone: nobody else gets it
    a.play(QUrl("https://example.com/two.gif"), "two", one);
    spin(300);
    CHECK(gotA == 2 && gotB == 0 && got3 == 1);
    // A shared screen: only its watchers get it, and only while it is allowed.
    int watchers = 0, seenA = 0, seenB = 0;
    c3.onWatched = [&](int n) { watchers = n; };
    a.onScreen = [&](int, const QByteArray &d) { if (d == "jpeg") ++seenA; };
    b.onScreen = [&](int, const QByteArray &) { ++seenB; };
    const int c3Id = a.others[1].id;
    a.watch(c3Id);
    spin(150);
    CHECK(watchers == 0); // not shared yet
    c3.me.share = true;
    c3.introduce();
    spin(150);
    CHECK(watchers == 1 && a.others[1].share);
    c3.sendScreen("jpeg");
    spin(250);
    CHECK(seenA == 1 && seenB == 0);
    c3.sendScreen("jpeg");
    c3.sendScreen(QByteArray(Server::MaxPictureBytes + 1, 'x'));
    spin(250);
    CHECK(seenA == 2);
    c3.me.share = false;
    c3.introduce();
    c3.me.share = true; // a client that keeps sending after it said no
    c3.sendScreen("jpeg");
    spin(250);
    CHECK(seenA == 2 && watchers == 0);
    a.watch(0);
    c3.close();
    spin(200);

    // Misbehaving peers. A client that never pings is dropped, so is one that sends a huge message.
    bool idleDropped = false, bigDropped = false;
    QWebSocket idle, big;
    QObject::connect(&idle, &QWebSocket::disconnected, [&] { idleDropped = true; });
    QObject::connect(&big, &QWebSocket::disconnected, [&] { bigDropped = true; });
    QObject::connect(&big, &QWebSocket::connected, [&] { big.sendTextMessage(QString(100000, 'x')); });
    idle.open(url);
    big.open(url);
    // One address behind the proxy cannot take every place; what it says itself about its address does not count.
    int refused = 0;
    std::vector<std::unique_ptr<QWebSocket>> crowd;
    for (int i = 0; i < Server::MaxFromOne + 6; ++i) {
        auto &s = *crowd.emplace_back(std::make_unique<QWebSocket>());
        QObject::connect(&s, &QWebSocket::disconnected, [&] { ++refused; });
        QNetworkRequest from(url);
        from.setRawHeader("X-Forwarded-For", QByteArray::number(i) + ".1.1.1, " + (i < Server::MaxFromOne + 5 ? "203.0.113.7" : "203.0.113.8"));
        s.open(from);
    }
    // A server that accepts the connection and then goes silent.
    QWebSocketServer mute("mute", QWebSocketServer::NonSecureMode);
    CHECK(mute.listen(QHostAddress::LocalHost));
    bool noticed = false;
    Client c;
    c.onPeers = [&](int n) { noticed = noticed || n == 0; };
    c.open(QUrl(QString("ws://127.0.0.1:%1").arg(mute.serverPort())), "room");
    spin(1000);
    CHECK(bigDropped);
    CHECK(refused == 5);
    crowd.clear();
    CHECK(!idleDropped && !noticed);
    spin(12500);
    CHECK(idleDropped);
    CHECK(noticed);
    CHECK(peers == 2); // the well-behaved clients stayed

    std::printf("OK, start difference %lld ms\n", (long long)qAbs(startA - startB));
}
