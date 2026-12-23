#pragma once
#include "net.h"
#include <QAudioOutput>
#include <QBuffer>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMediaPlayer>
#include <QMouseEvent>
#include <QMovie>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QVideoFrame>
#include <QVideoSink>
#include <QWidget>
#include <QWindow>
#include <functional>
#include <utility>
#ifdef HAVE_LAYER_SHELL
#include <LayerShellQt/window.h>
#endif

// Shows a frameless window at this place of the screen, above everything.
inline void showOnTop(QWidget *win, QScreen *scr, const QRect &at) {
    win->setScreen(scr);
    win->setGeometry(at.translated(scr->geometry().topLeft()));
#ifdef HAVE_LAYER_SHELL
    if (QGuiApplication::platformName().startsWith("wayland")) { // Wayland ignores "stay on top" and positions
        using LayerShellQt::Window;
        win->winId();
        auto *w = Window::get(win->windowHandle());
        w->setLayer(Window::LayerOverlay);
        w->setAnchors(Window::Anchors(Window::AnchorTop | Window::AnchorLeft));
        w->setMargins(QMargins(at.x(), at.y(), 0, 0));
        w->setExclusiveZone(-1);
        w->setKeyboardInteractivity(Window::KeyboardInteractivityNone);
        w->setScope("gifparty");
    }
#endif
    win->show();
}

// Lets the mouse take the playing GIFs. The GIFs themselves never see the mouse; this invisible window
// covers the screen and is open only over them. It stands still, so a dragged GIF does not shake:
// on Wayland a window that moves under the mouse gets positions counted from where it was before.
class Grip : public QWidget {
public:
    std::function<void(int id, QPoint corner)> onDrag;

    Grip() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setCursor(Qt::OpenHandCursor);
    }
    bool dragging() const { return held; }
    // The newest is the last one.
    void cover(QScreen *scr, const QList<std::pair<int, QRect>> &rects) {
        gifs = rects;
        if (held) return; // the mouse is ours until the button is let go
        if (gifs.isEmpty() || !scr) return hide();
        QRegion open;
        for (const auto &[id, rect] : gifs) open += rect;
        setMask(open);
        if (screen() != scr) hide(); // a layer-shell window stays on the screen it was opened on
        if (!isVisible()) showOnTop(this, scr, QRect(QPoint(), scr->size()));
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(rect(), QColor(0, 0, 0, 1)); } // Windows lets clicks through fully clear pixels
    void mousePressEvent(QMouseEvent *e) override {
        for (auto it = gifs.crbegin(); it != gifs.crend(); ++it) {
            if (!it->second.contains(e->pos())) continue;
            if (e->button() != Qt::LeftButton) return;
            held = it->first;
            from = e->pos() - it->second.topLeft();
            return setCursor(Qt::ClosedHandCursor);
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override { if (held) onDrag(held, e->pos() - from); }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton || !held) return;
        onDrag(std::exchange(held, 0), e->pos() - from);
        setCursor(Qt::OpenHandCursor);
    }

private:
    QList<std::pair<int, QRect>> gifs;
    int held = 0; // ids start from 1
    QPoint from;
};

// One playing GIF, video or sound. Clicks pass through it. Deletes itself when done.
// shortcut: video frames are converted on the CPU, switch to QVideoWidget if large videos stutter.
class Overlay : public QWidget {
    friend struct UiTest;

public:
    std::function<void(const QImage &)> onPreview; // first picture, for the library card
    QString tag; // the sender's name, written on it
    std::function<void()> onPlaced; // it appeared or moved
    std::function<void()> onLoaded; // called once, when begin() can start without delay
    static constexpr int MaxMovingPixels = 4'000'000; // 8000x8000 fits in 2 MB and takes half a second a frame, in the window's thread

    Overlay(const QByteArray &bytes, const QString &mime, const Look &look, float volume, int gifMs, QScreen *scr)
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                               | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus),
          look(look), gifMs(gifMs), scr(scr) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        ticker.setInterval(16);
        ticker.setTimerType(Qt::PreciseTimer);
        connect(&ticker, &QTimer::timeout, this, [this] { step(); });
        buf.setData(bytes);
        buf.open(QIODevice::ReadOnly);
        if (mime.startsWith("image/")) {
            movie = new QMovie(&buf, {}, this);
            connect(movie, &QMovie::frameChanged, this, [this] { setFrame(movie->currentImage()); });
            // A GIF with a finite loop count would otherwise freeze on its last frame.
            connect(movie, &QMovie::finished, this, [this] { if (movie->frameCount() > 1) movie->start(); });
        } else {
            player = new QMediaPlayer(this);
            audio = new QAudioOutput(this);
            audio->setVolume(volume);
            player->setAudioOutput(audio);
            auto *sink = new QVideoSink(this);
            player->setVideoSink(sink);
            connect(sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &f) {
                if (f.isValid() && (onPreview || (begun && !this->look.soundOnly))) setFrame(f.toImage());
            });
            connect(player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus s) {
                if (s == QMediaPlayer::EndOfMedia || s == QMediaPlayer::InvalidMedia) finish();
                if (s == QMediaPlayer::LoadedMedia || s == QMediaPlayer::BufferedMedia) loaded();
            });
            player->setSourceDevice(&buf);
            player->pause(); // opens the decoder now rather than at the start moment
        }
    }
    ~Overlay() { delete player; } // before buf, which it reads from another thread

    // Where it is, counted from the corner of its screen; empty while it is not visible.
    QRect where() const { return isVisible() ? at : QRect(); }
    QScreen *onScreen() const { return scr; }
    void moveTo(QPointF pos) {
        look.pos = pos;
        if (look.effect == Effect::Bounce) shown.restart(); // flies on from here
        if (isVisible()) place();
        update(); // Wayland applies the move with the next picture
    }
    // The position that puts its corner here.
    QPointF posFor(QPoint corner) const {
        const QSize room = scr ? scr->size() - at.size() : QSize();
        return {std::clamp(corner.x() / double(std::max(1, room.width())), 0.0, 1.0), std::clamp(corner.y() / double(std::max(1, room.height())), 0.0, 1.0)};
    }

    // Call after setting onLoaded.
    void load() {
        if (movie) QTimer::singleShot(0, this, [this] { movie->jumpToFrame(0); loaded(); });
    }
    void begin(qint64 lateMs) {
        begun = true;
        if (movie) {
            if (qint64(frame.width()) * frame.height() <= MaxMovingPixels) movie->start(); // a larger one stands still
            setFrame(frame); // a still picture sends no further frames
            if (movie->state() == QMovie::NotRunning && frame.isNull()) return finish();
        } else {
            // A short clip without sound is a GIF in all but name.
            if (!player->hasAudio() && player->duration() > 0 && player->duration() < (gifMs ? gifMs : 60000)) {
                player->setLoops(QMediaPlayer::Infinite);
                looped = true;
            }
            if (lateMs > 100 && lateMs < player->duration()) player->setPosition(lateMs);
            player->play();
            setFrame(frame);
        }
        if (gifMs && endless()) QTimer::singleShot(gifMs, this, [this] { finish(); });
    }
    bool endless() const { return movie || looped; } // does not end by itself
    // A video or a sound that has a length: can be paused and moved to another moment.
    bool seekable() const { return player && begun && !looped && player->duration() > 0; }
    bool paused() const { return player && player->playbackState() == QMediaPlayer::PausedState; }
    qint64 position() const { return player ? player->position() : 0; }
    qint64 duration() const { return player ? player->duration() : 0; }
    void seek(bool pause, qint64 ms) {
        if (!player || !begun || player->duration() <= 0) return; // also a clip that loops here: the sender's limit may differ
        player->setPosition(std::clamp<qint64>(ms, 0, player->duration()));
        pause ? player->pause() : player->play();
    }
    void setVolume(float v) { if (audio) audio->setVolume(v); }
    void finish() {
        begun = false; // a late frame would show it again
        hide();
        deleteLater();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QRectF still(QPointF(margin), at.size());
        Effect::draw(p, pose, still.center());
        p.drawImage(still, frame);
        if (tag.isEmpty()) return;
        p.setRenderHint(QPainter::Antialiasing);
        QFont font = p.font();
        font.setPixelSize(15);
        font.setBold(true);
        p.setFont(font);
        const QString text = p.fontMetrics().elidedText(tag, Qt::ElideRight, int(still.width()) - 32);
        const QRectF plate(still.left() + 8, still.bottom() - 34, p.fontMetrics().horizontalAdvance(text) + 16, 26);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        p.drawRoundedRect(plate, 13, 13);
        p.setPen(Qt::white);
        p.drawText(plate, Qt::AlignCenter, text);
    }

private:
    void loaded() { if (auto f = std::exchange(onLoaded, {})) f(); }
    void setFrame(const QImage &img) {
        if (img.isNull()) return;
        frame = img;
        if (auto f = std::exchange(onPreview, {})) f(img);
        if (!begun || look.soundOnly) return;
        if (!isVisible()) {
            shown.start();
            if (look.effect) ticker.start();
            place();
        }
        update();
    }
    // The next picture of an effect.
    void step() {
        if (!isVisible()) return ticker.stop();
        const bool wander = look.effect == Effect::Bounce;
        place(wander && ++steps % 8 == 0); // the mouse needs its place only now and then
        update();
        if (!Effect::lasts(look.effect) && shown.elapsed() > Effect::EntrySeconds * 1000) ticker.stop();
    }
    void place(bool tell = true) {
        if (!scr) scr = QGuiApplication::primaryScreen();
        if (!scr) return;
        const QRect area = scr->geometry();
        const QSize size = frame.size().scaled(area.size() / (look.size == 0 ? 5 : look.size == 1 ? 3 : 2), Qt::KeepAspectRatio).expandedTo({1, 1});
        const double s = shown.elapsed() / 1000.0;
        const QPointF pos = look.effect == Effect::Bounce ? Effect::bounce(look.pos, s) : look.pos;
        at = QRect(QPoint(int(pos.x() * (area.width() - size.width())), int(pos.y() * (area.height() - size.height()))), size);
        pose = Effect::pose(look.effect, s, at, area.size());
        const bool turns = look.effect == Effect::Spin || look.effect == Effect::Swing, grows = look.effect == Effect::Pop || look.effect == Effect::Pulse;
        const int around = turns ? int(std::hypot(size.width(), size.height())) : 0;
        margin = turns ? QPoint((around - size.width()) / 2 + 1, (around - size.height()) / 2 + 1) : grows ? QPoint(size.width() / 8 + 1, size.height() / 8 + 1) : QPoint();
        showOnTop(this, scr, at.adjusted(-margin.x(), -margin.y(), margin.x(), margin.y()).translated(pose.shift.toPoint()));
        if (tell && onPlaced) onPlaced();
    }

    Look look;
    int gifMs; // 0: until it is taken away
    QRect at; // where it stands; an effect may draw it elsewhere
    QPointer<QScreen> scr; // the monitor may be unplugged before the start
    QBuffer buf;
    QImage frame;
    bool begun = false, looped = false;
    Effect::Pose pose;
    QPoint margin; // room around the GIF for turning and growing
    QTimer ticker;
    QElapsedTimer shown;
    int steps = 0;
    QMovie *movie = nullptr;
    QMediaPlayer *player = nullptr;
    QAudioOutput *audio = nullptr;
};
