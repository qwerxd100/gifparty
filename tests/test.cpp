// Two clients whose clocks differ by 700 ms must start the same link at the same real moment.
#include "../library.h"
#include "../net.h"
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
    Library l(tmp.path());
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

    CHECK(testLibrary() == 0);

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
    CHECK(qAbs(startA - startB) <= 20);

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
    int id = 0, moved = 0, movedA = 0, stopped = 0;
    QPointF at;
    a.onPrepare = [&](const Play &p) { id = p.id; a.ready(p.id); };
    b.onPrepare = [&](const Play &p) { b.ready(p.id); };
    a.onMove = [&](int, QPointF) { ++movedA; };
    b.onMove = [&](int i, QPointF p) { if (i == id) { ++moved; at = p; } };
    b.onStop = [&](int i) { if (i == id) ++stopped; };
    a.play(QUrl("https://example.com/m.gif"), "m", {});
    spin(600);
    CHECK(id);
    b.move(id, {0.1, 0.1});
    b.stop(id);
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

    // A GIF for one friend reaches only that friend.
    Client c3;
    int gotB = 0, got3 = 0, gotA = 0;
    a.onPrepare = [&](const Play &p) { ++gotA; a.ready(p.id); };
    b.onPrepare = [&](const Play &p) { ++gotB; b.ready(p.id); };
    c3.onPrepare = [&](const Play &p) { ++got3; c3.ready(p.id); };
    c3.me = {0, "  Third\n" + QString(100, 'x'), {1920, 1080}};
    c3.open(url, "room");
    spin(1000);
    CHECK(a.others.size() == 2 && a.others[1].name.size() == 24 && a.others[1].name.startsWith("Third x") && a.others[1].screen == QSize(1920, 1080));
    Look one;
    one.to = a.others[1].id;
    a.play(QUrl("https://example.com/one.gif"), "one", one);
    spin(1200);
    CHECK(gotA == 1 && gotB == 0 && got3 == 1);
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
    // A server that accepts the connection and then goes silent.
    QWebSocketServer mute("mute", QWebSocketServer::NonSecureMode);
    CHECK(mute.listen(QHostAddress::LocalHost));
    bool noticed = false;
    Client c;
    c.onPeers = [&](int n) { noticed = noticed || n == 0; };
    c.open(QUrl(QString("ws://127.0.0.1:%1").arg(mute.serverPort())), "room");
    spin(1000);
    CHECK(bigDropped);
    CHECK(!idleDropped && !noticed);
    spin(12500);
    CHECK(idleDropped);
    CHECK(noticed);
    CHECK(peers == 2); // the well-behaved clients stayed

    std::printf("OK, start difference %lld ms\n", (long long)qAbs(startA - startB));
}
