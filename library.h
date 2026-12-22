#pragma once
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>
#include <QUrl>
#include <algorithm>

struct Card {
    QString url; // https://… or file://… for my own files
    QString title;
    QString kind; // gif, video, sound
    QString folder{};
    QString hotkey{};
    bool fav = false;
    qint64 played = 0; // 0: not in Recent
    QString thumb{};   // web address of the picture, search results only
};

// Everything the user played or kept, stored in library.json next to the thumbnails.
class Library {
public:
    static constexpr int MaxRecent = 100;
    QList<Card> cards;
    QStringList folders;

    explicit Library(const QString &path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)) : dir(path) {
        dir.mkpath("thumbs");
        dir.mkpath("files");
        QFile f(dir.filePath("library.json"));
        if (!f.open(QIODevice::ReadOnly)) {
            unread = f.exists();
            return;
        }
        const auto doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject()) { // keep the damaged file: the next save would overwrite it
            f.close();
            QFile::rename(f.fileName(), f.fileName() + QString(".broken-%1").arg(QDateTime::currentSecsSinceEpoch()));
            return;
        }
        for (const auto &v : doc["folders"].toArray()) folders << v.toString();
        for (const auto &v : doc["cards"].toArray()) {
            const auto o = v.toObject();
            cards << Card{o["url"].toString(), o["title"].toString(), o["kind"].toString(), o["folder"].toString(),
                          o["hotkey"].toString(), o["fav"].toBool(), o["played"].toInteger(), {}};
        }
        // Pictures of friends' GIFs and copies that were never sent belong to no card.
        QSet<QString> used;
        for (const Card &c : cards) used << QFileInfo(thumbFile(c.url)).fileName() << QUrl(c.url).fileName();
        for (const char *sub : {"thumbs", "files"})
            for (const QFileInfo &old : QDir(dir.filePath(sub)).entryInfoList(QDir::Files))
                if (!used.contains(old.fileName())) QFile::remove(old.filePath());
    }

    bool save() const {
        if (unread) return false; // the old one is there but could not be read: keep it
        QJsonArray list;
        for (const Card &c : cards)
            list << QJsonObject{{"url", c.url}, {"title", c.title}, {"kind", c.kind}, {"folder", c.folder},
                                {"hotkey", c.hotkey}, {"fav", c.fav}, {"played", c.played}};
        QSaveFile f(dir.filePath("library.json"));
        return f.open(QIODevice::WriteOnly)
            && f.write(QJsonDocument(QJsonObject{{"folders", QJsonArray::fromStringList(folders)}, {"cards", list}}).toJson()) > 0
            && f.commit();
    }

    Card *find(const QString &url) {
        const auto it = std::find_if(cards.begin(), cards.end(), [&](const Card &c) { return c.url == url; });
        return it == cards.end() ? nullptr : &*it;
    }
    // The stored card for this link, added if new.
    Card &keep(const Card &c) {
        if (auto *old = find(c.url)) return *old;
        cards << c;
        return cards.last();
    }
    void markPlayed(const Card &c) {
        keep(c).played = QDateTime::currentMSecsSinceEpoch();
        prune();
    }
    // Drops cards nothing refers to any more, and the oldest ones beyond MaxRecent.
    void prune() {
        std::stable_sort(cards.begin(), cards.end(), [](auto &a, auto &b) { return a.played > b.played; });
        int recent = 0;
        cards.removeIf([&](const Card &c) {
            const bool kept = c.fav || !c.folder.isEmpty() || !c.hotkey.isEmpty();
            if (kept || (c.played && ++recent <= MaxRecent)) return false;
            QFile::remove(thumbFile(c.url));
            const QString file = QUrl(c.url).toLocalFile();
            if (file.startsWith(dir.absoluteFilePath("files") + "/")) QFile::remove(file); // ours, never the user's own
            return true;
        });
    }
    void removeFolder(const QString &name) {
        folders.removeAll(name);
        for (Card &c : cards) if (c.folder == name) c.folder.clear();
        prune();
    }

    // view: recent, fav, sounds or folder:<name>
    QList<Card> view(const QString &v) const {
        QList<Card> r;
        for (const Card &c : cards)
            if ((v == "recent" && c.played) || (v == "fav" && c.fav) || (v == "sounds" && c.kind == "sound")
                || (v.startsWith("folder:") && c.folder == v.mid(7)))
                r << c;
        return r;
    }

    // Stores a copy of something that will not stay available; returns its file:// address or nothing.
    QString keepFile(const QByteArray &bytes, const QString &suffix) const {
        const QString path = dir.absoluteFilePath("files/" + QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex() + "." + suffix);
        QSaveFile f(path);
        const bool ok = f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
        return ok ? QUrl::fromLocalFile(path).toString() : QString();
    }

    QString thumbFile(const QString &url) const {
        return dir.filePath("thumbs/" + QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex() + ".png");
    }
    void saveThumb(const QString &url, const QImage &img) const {
        img.scaled(480, 270, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(thumbFile(url));
    }

private:
    QDir dir;
    bool unread = false;
};
