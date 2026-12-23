#pragma once
#include "effects.h"
#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QNetworkRequest>
#include <QPointF>
#include <QRandomGenerator>
#include <QSet>
#include <QSize>
#include <QTimer>
#include <QUrl>
#include <QWebSocket>
#include <QWebSocketServer>
#include <algorithm>
#include <functional>
#include <utility>

// Playing a link: play -> server sends "prepare" -> everyone downloads and answers "ready"
// (a failed download answers too, so nobody waits for it) -> server sends "start" with a moment on its own clock -> clients convert it to theirs.

// How a link is shown; chosen by the sender.
struct Look {
    bool soundOnly = false;
    int size = 1;           // 0 small, 1 medium, 2 large
    QPointF pos{-1, -1};    // 0..1 across the free space; negative: random, the same for everyone
    int to = 0;             // Person::id; 0: everyone in the channel
    int effect = 0;         // Effect::Id
};
struct Person {
    int id = 0;             // given by the server
    QString name;           // may be empty
    QSize screen;           // empty if unknown
    bool share = false;     // lets the others see small pictures of the screen
};
struct Play {
    int id;
    QUrl url;               // empty for a sent file
    QString name;
    bool mine;
    Look look;
    QByteArray bytes;       // a sent file
    QString from{};         // the sender's name, may be empty
};

constexpr int MaxFileBytes = 10 * 1024 * 1024; // as much as a free Discord upload
constexpr int MaxTextBytes = 4096;
constexpr int FrameBytes = 64 * 1024;

inline void setLimits(QWebSocket &s) {
    s.setMaxAllowedIncomingMessageSize(MaxFileBytes + 2 * MaxTextBytes);
    s.setMaxAllowedIncomingFrameSize(2 * FrameBytes); // the message limit alone still buffers a huge frame
    s.setOutgoingFrameSize(FrameBytes); // small frames: each one shows the other side we are alive
}

inline QString pack(const QJsonObject &o) {
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
inline QJsonObject unpack(const QString &s) {
    return QJsonDocument::fromJson(s.toUtf8()).object();
}

// https only: otherwise a friend's link could make this machine call plain-http devices on its LAN.
inline bool urlAllowed(const QUrl &u) {
    static const bool allowHttp = qEnvironmentVariableIsSet("GIFPARTY_ALLOW_HTTP"); // local testing
    return u.isValid() && !u.host().isEmpty()
        && (u.scheme() == "https" || (allowHttp && u.scheme() == "http"));
}

class Server {
public:
    static constexpr quint16 DefaultPort = 28765;
    static constexpr int BarrierMs = 5000;    // how long the first ready client waits for the others
    static constexpr int MaxWaitMs = 120000;  // nobody is ready
    static constexpr int MaxPeers = 500;
    static constexpr int MaxFromOne = 32; // connections from one address: one person must not take all the places
    static constexpr qint64 MaxQueuedBytes = 512 * 1024 * 1024; // for everyone together; server/install.sh allows 1 GB
    static constexpr int MaxPictureBytes = 150 * 1024, MinPictureGapMs = 200; // of a shared screen
    static constexpr int MaxListed = 50;   // people named in one channel
    static constexpr int LeadMs = 300;     // time for "start" to reach everyone
    static constexpr int MinPlayGapMs = 1000;
    static constexpr int MaxMovesPerSecond = 60; // a client sends 30 while its GIF is dragged
    static constexpr int SilentMs = 10000; // clients ping every 2 s, so this one is gone

    Server() : ws("gifparty", QWebSocketServer::NonSecureMode) {
        clock.start();
        QObject::connect(&reaper, &QTimer::timeout, &ws, [this] {
            for (auto *s : peers.keys())
                if (peers.contains(s) && (clock.elapsed() - peers[s].lastSeen > SilentMs || s->bytesToWrite() > 4 * MaxFileBytes)) s->abort(); // gone, or never reads
        });
        reaper.start(2000);
        QObject::connect(&ws, &QWebSocketServer::newConnection, &ws, [this] {
            while (auto *s = ws.nextPendingConnection()) accept(s);
        });
    }
    bool listen(quint16 port, const QHostAddress &address = QHostAddress::Any) { return ws.listen(address, port); }
    quint16 port() const { return ws.serverPort(); }
    QString error() const { return ws.errorString(); }

private:
    struct Peer { QString from, channel; qint64 lastPlay = -MinPlayGapMs; qint64 lastSeen = 0;
                  int id = 0; QString name; int w = 0, h = 0; bool share = false; int watching = 0, watchers = 0; qint64 lastPicture = 0; QList<int> own; qint64 second = 0; int moves = 0; };
    struct Round { QString channel; QSet<QWebSocket *> waiting; bool counting = false; };

    void accept(QWebSocket *s) {
        if (peers.size() >= MaxPeers) {
            s->abort();
            s->deleteLater();
            return;
        }
        const QString from = origin(*s);
        if (!from.isEmpty() && std::count_if(peers.cbegin(), peers.cend(), [&](const Peer &p) { return p.from == from; }) >= MaxFromOne) {
            s->abort();
            s->deleteLater();
            return;
        }
        setLimits(*s);
        peers[s].from = from;
        peers[s].lastSeen = clock.elapsed();
        peers[s].id = ++lastPerson;
        QObject::connect(s, &QWebSocket::textMessageReceived, &ws, [this, s](const QString &m) {
            if (m.size() > MaxTextBytes) return s->abort();
            handle(s, unpack(m));
        });
        QObject::connect(s, &QWebSocket::binaryFrameReceived, &ws, [this, s] {
            if (peers.contains(s)) peers[s].lastSeen = clock.elapsed();
        });
        QObject::connect(s, &QWebSocket::binaryMessageReceived, &ws, [this, s](const QByteArray &m) {
            const qsizetype head = m.left(MaxTextBytes).indexOf('\n');
            if (head <= 0 || m.size() <= head + 1) return;
            const auto about = unpack(QString::fromUtf8(m.left(head)));
            if (about["t"].toString() == "screen") picture(s, m.mid(head + 1));
            else launch(s, about, m.mid(head + 1));
        });
        QObject::connect(s, &QWebSocket::disconnected, &ws, [this, s] {
            const Peer gone = peers.take(s);
            for (int id : rounds.keys()) ready(s, id, false);
            for (int id : gone.own) broadcast(gone.channel, {{"t", "stop"}, {"id", id}}); // nobody is left to take them off the others' screens
            announce(gone.channel);
            countWatchers(gone.channel);
            s->deleteLater();
        });
    }

    // The address behind the proxy on this machine; for IPv6 the network, a home has all of it. Empty: this machine itself.
    static QString origin(const QWebSocket &s) {
        QHostAddress a = s.peerAddress();
        if (a.isLoopback()) a = QHostAddress(QString::fromLatin1(s.request().rawHeader("X-Forwarded-For").split(',').last().trimmed()));
        bool v4 = false;
        if (const quint32 ip = a.toIPv4Address(&v4); v4) return QHostAddress(ip).toString();
        const Q_IPV6ADDR ip = a.toIPv6Address();
        return a.isNull() ? QString() : QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(ip.c), 8).toHex());
    }

    void handle(QWebSocket *s, const QJsonObject &m) {
        if (!peers.contains(s)) return;
        if (s->bytesToWrite() > 4 * MaxFileBytes) return s->abort(); // sends requests but never reads replies
        const QString t = m["t"].toString();
        Peer &p = peers[s];
        p.lastSeen = clock.elapsed();
        if (t == "ping") {
            s->sendTextMessage(pack({{"t", "pong"}, {"c", m["c"]}, {"s", clock.elapsed()}}));
        } else if (t == "join" && p.channel.isEmpty()) {
            p.channel = m["ch"].toString().left(64);
            introduce(p, m);
        } else if (t == "me" && !p.channel.isEmpty()) {
            if (!tooMany(p)) introduce(p, m);
        } else if (t == "watch" && !p.channel.isEmpty()) {
            if (tooMany(p)) return;
            p.watching = m["id"].toInt();
            countWatchers(p.channel);
        } else if (t == "ready") {
            ready(s, m["id"].toInt(), m["ok"].toBool());
        } else if ((t == "move" || t == "stop") && p.own.contains(m["id"].toInt())) {
            if (t == "move" && tooMany(p)) return;
            QJsonObject out{{"t", t}, {"id", m["id"].toInt()}};
            if (t == "move") for (const char *k : {"x", "y"}) out[k] = std::clamp(m[k].toDouble(), 0.0, 1.0);
            broadcast(p.channel, out, s);
        } else if (t == "seek" && p.own.contains(m["id"].toInt())) {
            if (tooMany(p)) return;
            broadcast(p.channel, {{"t", t}, {"id", m["id"].toInt()}, {"paused", m["paused"].toBool()}, {"pos", std::max<qint64>(0, m["pos"].toInteger())}}, s);
        } else if (t == "play" && urlAllowed(QUrl(m["url"].toString()))) {
            launch(s, m, {});
        }
    }

    void launch(QWebSocket *s, const QJsonObject &m, const QByteArray &file) {
        if (!peers.contains(s)) return;
        Peer &p = peers[s];
        if (p.channel.isEmpty() || clock.elapsed() - p.lastPlay < MinPlayGapMs) return;
        p.lastPlay = clock.elapsed();
        const int id = ++lastId;
        p.own << id;
        if (p.own.size() > 16) p.own.removeFirst(); // far more than fit on a screen
        const auto place = [](const QJsonValue &v) {
            const double d = v.toDouble(-1);
            return d < 0 ? QRandomGenerator::global()->generateDouble() : std::min(d, 1.0);
        };
        QJsonObject out{{"t", "prepare"}, {"id", id}, {"name", m["name"].toString().left(100)},
                        {"sound", m["sound"].toBool()}, {"size", std::clamp(m["size"].toInt(1), 0, 2)}, {"effect", std::clamp(m["effect"].toInt(), 0, Effect::Count - 1)},
                        {"x", place(m["x"])}, {"y", place(m["y"])}};
        out["from"] = p.name;
        if (file.isEmpty()) out["url"] = m["url"];
        auto to = members(p.channel);
        if (const int only = m["to"].toInt()) // the sender takes part too: it learns when the GIF starts
            to.removeIf([&](QWebSocket *peer) { return peer != s && peers[peer].id != only; });
        qint64 queued = file.size() * to.size(); // one crowded channel must not take all the memory
        for (auto it = peers.cbegin(); it != peers.cend(); ++it) queued += it.key()->bytesToWrite();
        if (queued > MaxQueuedBytes) return;
        rounds[id] = {p.channel, QSet<QWebSocket *>(to.begin(), to.end())};
        for (auto *peer : to) {
            out["mine"] = peer == s;
            if (file.isEmpty()) peer->sendTextMessage(pack(out));
            else peer->sendBinaryMessage(pack(out).toUtf8() + '\n' + file);
        }
        QTimer::singleShot(MaxWaitMs, &ws, [this, id] { start(id); });
    }

    void introduce(Peer &p, const QJsonObject &m) {
        p.name = m["name"].toString().simplified().left(24);
        p.w = std::clamp(m["w"].toInt(), 0, 20000);
        p.h = std::clamp(m["h"].toInt(), 0, 20000);
        p.share = m["share"].toBool();
        announce(p.channel);
        countWatchers(p.channel);
    }
    // Pictures of a screen go only to those who look at it, and only while its owner allows it.
    void picture(QWebSocket *s, const QByteArray &jpeg) {
        if (!peers.contains(s)) return;
        Peer &p = peers[s];
        if (!p.share || jpeg.size() > MaxPictureBytes || clock.elapsed() - p.lastPicture < MinPictureGapMs) return;
        p.lastPicture = clock.elapsed();
        const QByteArray out = pack({{"t", "screen"}, {"id", p.id}}).toUtf8() + '\n' + jpeg;
        for (auto *peer : members(p.channel))
            if (peer != s && peers[peer].watching == p.id && peer->bytesToWrite() < 2 * MaxPictureBytes) peer->sendBinaryMessage(out); // a slow one skips some
    }
    void countWatchers(const QString &ch) {
        const auto all = members(ch);
        QHash<int, int> n;
        for (auto *s : all) if (peers[s].watching != peers[s].id) ++n[peers[s].watching];
        for (auto *s : all) {
            Peer &p = peers[s];
            const int now = p.share ? n.value(p.id) : 0;
            if (std::exchange(p.watchers, now) != now) s->sendTextMessage(pack({{"t", "watched"}, {"n", now}}));
        }
    }
    bool tooMany(Peer &p) const {
        if (const qint64 second = clock.elapsed() / 1000; std::exchange(p.second, second) != second) p.moves = 0;
        return ++p.moves > MaxMovesPerSecond;
    }
    void ready(QWebSocket *s, int id, bool ok) {
        auto it = rounds.find(id);
        if (it == rounds.end() || !it->waiting.remove(s)) return;
        if (it->waiting.isEmpty()) return start(id);
        if (ok && !std::exchange(it->counting, true))
            QTimer::singleShot(BarrierMs, &ws, [this, id] { start(id); });
    }
    void start(int id) {
        if (!rounds.contains(id)) return;
        broadcast(rounds.take(id).channel, {{"t", "start"}, {"id", id}, {"at", clock.elapsed() + LeadMs}});
    }
    QList<QWebSocket *> members(const QString &ch) const {
        QList<QWebSocket *> r;
        for (auto it = peers.begin(); it != peers.end(); ++it)
            if (it->channel == ch) r << it.key();
        return r;
    }
    void broadcast(const QString &ch, const QJsonObject &m, QWebSocket *except = nullptr) {
        for (auto *s : members(ch)) if (s != except) s->sendTextMessage(pack(m));
    }
    void announce(const QString &ch) {
        if (ch.isEmpty()) return;
        auto all = members(ch);
        std::sort(all.begin(), all.end(), [this](auto *a, auto *b) { return peers[a].id < peers[b].id; });
        for (auto *s : all) {
            QJsonArray others;
            for (auto *o : all) {
                const Peer &p = peers[o];
                if (o != s && others.size() < MaxListed) others << QJsonObject{{"id", p.id}, {"name", p.name}, {"w", p.w}, {"h", p.h}, {"share", p.share}};
            }
            s->sendTextMessage(pack({{"t", "peers"}, {"n", int(all.size())}, {"others", others}}));
        }
    }

    QElapsedTimer clock;
    int lastId = 0, lastPerson = 0;
    QHash<QWebSocket *, Peer> peers;
    QHash<int, Round> rounds;
    QTimer reaper;
    QWebSocketServer ws; // last: its destruction disconnects handlers before the maps above go away
};

class Client {
public:
    std::function<void(const Play &)> onPrepare;
    std::function<void(int id, qint64 at)> onStart; // at: moment on now()'s clock
    std::function<void(int id, QPointF pos)> onMove; // the sender drags it
    std::function<void(int id, bool paused, qint64 ms)> onSeek; // the sender pauses it, goes on or jumps to this moment
    std::function<void(int id)> onStop;              // the sender took it away
    std::function<void(int people)> onPeers;        // 0: disconnected
    std::function<void(int people)> onWatched;      // how many look at my screen
    std::function<void(int id, const QByteArray &jpeg)> onScreen;
    Person me;            // set before open(), then introduce()
    QList<Person> others; // up to date when onPeers is called

    static constexpr int SilentMs = 8000;

    Client() {
        clock.start();
        setLimits(ws);
        pinger.setInterval(2000);
        retry.setSingleShot(true);
        QObject::connect(&pinger, &QTimer::timeout, &ws, [this] {
            if (now() - lastPong > SilentMs) ws.abort(); // sleep, Wi-Fi change: TCP itself takes minutes to notice
            else ping();
        });
        QObject::connect(&retry, &QTimer::timeout, &ws, [this] { dial(); });
        QObject::connect(&ws, &QWebSocket::connected, &ws, [this] {
            retry.stop();
            samples.clear();
            lastPong = now();
            introduce("join");
            ping();
            pinger.start();
        });
        QObject::connect(&ws, &QWebSocket::disconnected, &ws, [this] {
            pinger.stop();
            others.clear();
            watching = 0;
            if (onWatched) onWatched(0);
            if (onPeers) onPeers(0);
            retry.start(3000);
        });
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        QObject::connect(&ws, &QWebSocket::errorOccurred, &ws, [this] { retry.start(3000); });
#else // Ubuntu 24.04
        QObject::connect(&ws, QOverload<QAbstractSocket::SocketError>::of(&QWebSocket::error), &ws, [this] { retry.start(3000); });
#endif
        QObject::connect(&ws, &QWebSocket::textMessageReceived, &ws, [this](const QString &m) { handle(unpack(m), {}); });
        QObject::connect(&ws, &QWebSocket::binaryFrameReceived, &ws, [this] { lastPong = std::max(lastPong, now()); });
        QObject::connect(&ws, &QWebSocket::binaryMessageReceived, &ws, [this](const QByteArray &m) {
            const qsizetype head = m.indexOf('\n');
            if (head > 0) handle(unpack(QString::fromUtf8(m.left(head))), m.mid(head + 1));
        });
    }
    ~Client() { ws.disconnect(); }

    void open(const QUrl &server, const QString &ch) {
        url = server;
        channel = ch;
        dial();
    }
    void close() {
        channel.clear();
        ws.abort();
        retry.stop();
    }
    void introduce(const QString &how = "me") {
        send({{"t", how}, {"ch", channel}, {"name", me.name}, {"w", me.screen.width()}, {"h", me.screen.height()}, {"share", me.share}});
    }
    void watch(int id) { // 0: nobody
        if (std::exchange(watching, id) != id) send({{"t", "watch"}, {"id", id}});
    }
    void sendScreen(const QByteArray &jpeg) {
        if (!me.share || ws.bytesToWrite() > 0) return; // the connection is busy: the next picture will do
        ws.sendBinaryMessage(QByteArray("{\"t\":\"screen\"}\n") + jpeg);
    }
    void play(const QUrl &u, const QString &name, const Look &look) {
        QJsonObject o = describe(name, look);
        o["t"] = "play";
        o["url"] = u.toString(QUrl::FullyEncoded);
        send(o);
    }
    void sendFile(const QByteArray &bytes, const QString &name, const Look &look) {
        ws.sendBinaryMessage(pack(describe(name, look)).toUtf8() + '\n' + bytes);
        lastUpload = now();
        lastPong = lastUpload + bytes.size() / 50; // pings wait behind the upload: allow for a 50 KB/s uplink
    }
    void ready(int id, bool ok = true) { send({{"t", "ready"}, {"id", id}, {"ok", ok}}); }
    // Only for what this client has sent: the server ignores the rest.
    void move(int id, QPointF pos) { send({{"t", "move"}, {"id", id}, {"x", pos.x()}, {"y", pos.y()}}); }
    void seek(int id, bool paused, qint64 ms) { send({{"t", "seek"}, {"id", id}, {"paused", paused}, {"pos", ms}}); }
    void stop(int id) { send({{"t", "stop"}, {"id", id}}); }
    qint64 now() const { return clock.elapsed(); }
    QString error() const { return ws.errorString(); }

private:
    struct Sample { qint64 rtt, offset; };

    void dial() {
        ws.abort();
        retry.start(30000); // a server may take the connection and never answer
        ws.open(url);
    }
    void send(const QJsonObject &o) { ws.sendTextMessage(pack(o)); }
    static QJsonObject describe(const QString &name, const Look &l) {
        return {{"name", name.left(100)}, {"sound", l.soundOnly}, {"size", l.size}, {"x", l.pos.x()}, {"y", l.pos.y()}, {"to", l.to}, {"effect", l.effect}};
    }
    void ping() { send({{"t", "ping"}, {"c", now()}}); }
    void handle(const QJsonObject &m, const QByteArray &file) {
        const QString t = m["t"].toString();
        if (t == "pong") {
            const qint64 sent = m["c"].toInteger(), got = now();
            if (sent > lastUpload) lastPong = got; // an earlier ping did not wait behind the upload
            samples << Sample{got - sent, m["s"].toInteger() - (sent + got) / 2};
            // Only recent samples: the two clocks drift apart over hours.
            if (samples.size() > 8) samples.removeFirst();
            if (samples.size() < 5) ping();
        } else if (t == "peers") {
            others.clear();
            for (const auto &v : m["others"].toArray()) {
                const auto o = v.toObject();
                others << Person{o["id"].toInt(), o["name"].toString().simplified().left(24), {o["w"].toInt(), o["h"].toInt()}, o["share"].toBool()};
            }
            if (onPeers) onPeers(m["n"].toInt());
        } else if (t == "prepare") {
            const auto unit = [&](const char *k) { return std::clamp(m[k].toDouble(), 0.0, 1.0); };
            if (onPrepare) onPrepare({m["id"].toInt(), QUrl(m["url"].toString()), m["name"].toString().left(100), m["mine"].toBool(),
                                      {m["sound"].toBool(), std::clamp(m["size"].toInt(1), 0, 2), {unit("x"), unit("y")}, 0, std::clamp(m["effect"].toInt(), 0, Effect::Count - 1)}, file,
                                      m["from"].toString().simplified().left(24)});
        } else if (t == "watched") {
            if (onWatched) onWatched(m["n"].toInt());
        } else if (t == "screen") {
            if (onScreen && m["id"].toInt() == watching) onScreen(watching, file);
        } else if (t == "start") {
            if (onStart) onStart(m["id"].toInt(), m["at"].toInteger() - offset());
        } else if (t == "move") {
            if (onMove) onMove(m["id"].toInt(), {std::clamp(m["x"].toDouble(), 0.0, 1.0), std::clamp(m["y"].toDouble(), 0.0, 1.0)});
        } else if (t == "seek") {
            if (onSeek) onSeek(m["id"].toInt(), m["paused"].toBool(), std::max<qint64>(0, m["pos"].toInteger()));
        } else if (t == "stop") {
            if (onStop) onStop(m["id"].toInt());
        }
    }
    // The fastest round trip has the least queueing, so its estimate is the best one.
    qint64 offset() const {
        if (samples.isEmpty()) return 0;
        return std::min_element(samples.begin(), samples.end(),
                                [](auto &a, auto &b) { return a.rtt < b.rtt; })->offset;
    }

    QElapsedTimer clock;
    QUrl url;
    QString channel;
    QList<Sample> samples;
    qint64 lastPong = 0, lastUpload = 0;
    int watching = 0;
    QTimer pinger, retry;
    QWebSocket ws;
};
