#pragma once
#include "lang.h"
#include "net.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMimeDatabase>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <memory>

// Turns a pasted link into the bytes of a GIF, video or sound.
class Fetcher : public QObject {
public:
    struct Media { QByteArray bytes; QString mime, error; };
    using Done = std::function<void(const Media &)>;

    static constexpr qint64 MaxBytes = 50 * 1024 * 1024;
    static constexpr int DeadlineMs = 60000, YtDlpDeadlineMs = 90000;

    // Decided from the content, not from the server's header.
    static QString playableMime(const QByteArray &data) {
        static const QSet<QString> ok{
            "image/gif", "image/webp", "image/png", "image/jpeg", "video/mp4", "video/webm", "video/quicktime",
            "audio/mpeg", "audio/ogg", "audio/x-vorbis+ogg", "audio/x-opus+ogg", "audio/x-wav", "audio/vnd.wave",
            "audio/wav", "audio/mp4", "audio/flac"};
        if (data.mid(4, 4) == "ftyp") { // the MP4 family: every system's database names it in its own way
            static const QSet<QByteArray> pictures{"avif", "avis", "heic", "heix", "heim", "heis", "hevc", "hevx", "mif1", "msf1"};
            const QByteArray brand = data.mid(8, 4);
            return pictures.contains(brand) ? QString() : brand == "M4A " || brand == "M4B " ? "audio/mp4" : "video/mp4";
        }
        const QString mime = QMimeDatabase().mimeTypeForData(data).name();
        return ok.contains(mime) ? mime : QString();
    }

    void get(const QUrl &url, bool soundOnly, Done done) {
        if (!urlAllowed(url)) return done({{}, {}, T("ссылка должна начинаться с https://", "the link must start with https://", "посилання має починатися з https://")});
        if (needsYtDlp(url.host())) ytDlp(url, soundOnly, std::move(done));
        else download(url, true, std::move(done));
    }
    // Drops everything in flight; the callbacks see an error.
    void abortAll() {
        for (auto *r : net.findChildren<QNetworkReply *>()) r->abort();
        for (auto *p : findChildren<QProcess *>()) p->kill();
    }
    QNetworkAccessManager net;

    // Finds the GIF or video a page is about. A moving GIF wins over the same thing as MP4: it loops and
    // can be transparent. A still preview picture is the last resort.
    static QUrl mediaFromPage(const QByteArray &page, const QUrl &base) {
        const QString html = QString::fromUtf8(page.left(4 * 1024 * 1024)); // friends' links lead here: each search below takes time in proportion to the length
        static const QRegularExpression meta("<meta\\s[^<>]*+>", QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression name(R"((?:property|name)\s*=\s*["']([^"']+))", QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression content(R"(content\s*=\s*["']([^"']+))", QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression inBody(R"re(["']((?:https?:)?//[^"'\s<>?]++(?<=\.gif|\.mp4|\.webm)(?:\?[^"'\s<>]*+)?)["'])re", QRegularExpression::CaseInsensitiveOption);
        QUrl gif, video, picture, twitterGif;
        const auto address = [&](QString text) {
            QUrl u = base.resolved(QUrl(text.replace("&amp;", "&")));
            if (u.scheme() == "http" && base.scheme() == "https") u.setScheme("https");
            return u;
        };
        for (auto it = meta.globalMatch(html); it.hasNext();) {
            const QString tag = it.next().captured();
            const QString key = name.match(tag).captured(1).toLower(), value = content.match(tag).captured(1);
            if (value.isEmpty()) continue;
            const QUrl u = address(value);
            if (key == "og:image" || key == "og:image:url" || key == "og:image:secure_url") {
                if (gif.isEmpty() && u.path().endsWith(".gif", Qt::CaseInsensitive)) gif = u;
                if (picture.isEmpty()) picture = u;
            } else if (key == "twitter:image") { // on Tenor this is the same GIF, twice as heavy
                if (u.path().endsWith(".gif", Qt::CaseInsensitive)) twitterGif = u;
                if (picture.isEmpty()) picture = u;
            } else if (video.isEmpty() && (key == "og:video" || key == "og:video:url" || key == "og:video:secure_url" || key == "twitter:player:stream")) {
                video = u;
            }
        }
        if (gif.isEmpty()) gif = twitterGif;
        if (!gif.isEmpty()) return gif;
        if (!video.isEmpty()) return video;
        const auto m = inBody.match(html);
        return m.hasMatch() ? address(m.captured(1)) : picture;
    }

    static QString ytDlpPath() {
        const QString own = QStandardPaths::findExecutable("yt-dlp", {QCoreApplication::applicationDirPath()});
        return own.isEmpty() ? QStandardPaths::findExecutable("yt-dlp") : own;
    }

private:
    // A fixed list: yt-dlp opens any address it is given, so links from friends must not choose it freely.
    static bool needsYtDlp(const QString &host) {
        for (const char *site : {"youtube.com", "youtu.be", "tiktok.com", "instagram.com", "x.com", "twitter.com",
                                 "vimeo.com", "reddit.com", "soundcloud.com", "twitch.tv"})
            if (host == QLatin1String(site) || host.endsWith("." + QString(site))) return true;
        return false;
    }

    void download(const QUrl &url, bool followPage, Done done) {
        if (!urlAllowed(url)) return done({{}, {}, T("страница ведёт на адрес без https", "the page leads to an address without https", "сторінка веде на адресу без https")});
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, "Mozilla/5.0");
        req.setTransferTimeout(15000); // of silence
        auto *r = net.get(req);
        QTimer::singleShot(DeadlineMs, r, [r] { r->abort(); });
        connect(r, &QNetworkReply::downloadProgress, r, [r](qint64 got, qint64 total) {
            if (std::max(got, total) > MaxBytes) r->abort();
        });
        connect(r, &QNetworkReply::finished, this, [=, this] {
            r->deleteLater();
            if (r->error()) return done({{}, {}, T("не скачалось (или больше 50 МБ): ", "download failed (or over 50 MB): ", "не завантажилося (або більше 50 МБ): ") + r->errorString()});
            const QByteArray data = r->readAll();
            const QString mime = playableMime(data);
            if (!mime.isEmpty()) return done({data, mime, {}});
            const QUrl media = followPage ? mediaFromPage(data, r->url()) : QUrl();
            if (!media.isEmpty()) return download(media, false, done);
            done({{}, {}, T("по ссылке нет GIF, видео или звука", "no GIF, video or sound at this link", "за посиланням немає GIF, відео чи звуку")});
        });
    }

    void ytDlp(const QUrl &url, bool soundOnly, Done done) {
        const QString exe = ytDlpPath();
        if (exe.isEmpty()) return done({{}, {}, T("для ссылок с этого сайта нужна программа yt-dlp", "links from this site need the program yt-dlp", "для посилань із цього сайту потрібна програма yt-dlp")});
        auto dir = std::make_shared<QTemporaryDir>();
        auto *p = new QProcess(this);
        connect(p, &QProcess::finished, this, [=] {
            p->deleteLater();
            const auto files = QDir(dir->path()).entryList({"media.*"}, QDir::Files);
            QFile f(files.isEmpty() ? QString() : dir->filePath(files.first()));
            if (p->exitCode() || files.isEmpty() || f.size() > MaxBytes || !f.open(QIODevice::ReadOnly))
                return done({{}, {}, T("yt-dlp не смог скачать: ", "yt-dlp could not download: ", "yt-dlp не змогла завантажити: ") + QString::fromUtf8(p->readAllStandardError()).trimmed().right(200)});
            const QByteArray data = f.readAll();
            const QString mime = playableMime(data);
            done({data, mime, mime.isEmpty() ? T("yt-dlp скачал неизвестный формат", "yt-dlp downloaded an unknown format", "yt-dlp завантажила невідомий формат") : ""});
        });
        connect(p, &QProcess::errorOccurred, this, [=](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart) return; // the others also emit finished
            p->deleteLater();
            done({{}, {}, T("yt-dlp не запустился", "yt-dlp did not start", "yt-dlp не запустилася")});
        });
        QTimer::singleShot(YtDlpDeadlineMs, p, [p] { p->kill(); });
        p->start(exe, {"--ignore-config", "--use-extractors", "default,-generic", /* only sites it knows: a post may lead anywhere */ "--no-playlist", "--no-progress", "--max-filesize", "50M", "-f",
                       soundOnly ? "ba[ext=m4a]/ba/b[height<=480]" : "b[height<=720][ext=mp4]/b[height<=720]/ba[ext=m4a]/ba",
                       "-o", dir->filePath("media.%(ext)s"), "--", url.toString(QUrl::FullyEncoded)});
    }
};
