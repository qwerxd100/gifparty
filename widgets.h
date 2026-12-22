#pragma once
#include "effects.h"
#include "lang.h"
#include "theme.h"
#include <QImage>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QListView>
#include <QMouseEvent>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QWidget>
#include <functional>

// A small picture of a friend's screen, in its own proportions: shows where a GIF will land and how big; drag it anywhere.
class ScreenPicker : public QWidget {
public:
    QSizeF shape{16, 9};
    QImage picture; // what is on the friend's screen now, if shared
    std::function<void(QPointF)> onPick; // 0…1 of the free room, as in Look::pos

    ScreenPicker() {
        ticker.setInterval(16);
        connect(&ticker, &QTimer::timeout, this, [this] {
            if (played.elapsed() > 2500) ticker.stop();
            update();
        });
        setFixedHeight(136);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::OpenHandCursor);
        setAccessibleName(T("Место на экране, двигается стрелками", "Position on screen, moved with the arrow keys", "Місце на екрані, рухається стрілками"));
        setToolTip(T("Перетащи туда, где у друзей появится GIF", "Drag to where the GIF appears on your friends’ screens", "Перетягни туди, де в друзів з’явиться GIF"));
    }
    // Shows once what the GIF will do on the friends' screens.
    void play(int newEffect) {
        effect = newEffect;
        played.start();
        ticker.start();
    }
    void showScreen(QSize newScreen) {
        if (newScreen.isEmpty() || QSizeF(newScreen) != shape) picture = {};
        shape = newScreen.isEmpty() ? QSizeF(16, 9) : QSizeF(newScreen);
        update();
    }
    void show(QPointF newPos, bool isRandom, int newSize, const Theme &newTheme) {
        pos = newPos;
        random = isRandom;
        size = newSize;
        t = newTheme;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF s = screen();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(t.line));
        p.drawRoundedRect(QRectF(s.center().x() - 24, s.bottom() + 9, 48, 4), 2, 2);
        p.drawRect(QRectF(s.center().x() - 7, s.bottom() + 2, 14, 8));
        p.setPen(QPen(QColor(hasFocus() ? t.accent : t.line), 2));
        p.setBrush(QColor(t.bg));
        p.drawRoundedRect(s.adjusted(-3, -3, 3, 3), 8, 8);
        if (!picture.isNull()) {
            QPainterPath glass;
            glass.addRoundedRect(s, 5, 5);
            p.save();
            p.setClipPath(glass);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(s, picture);
            p.restore();
        }
        if (random && !ticker.isActive()) {
            QColor ghost(t.accent);
            ghost.setAlpha(190);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(ghost, 1.5, Qt::DashLine));
            for (QPointF at : {QPointF(0.05, 0.1), QPointF(0.95, 0.45), QPointF(0.2, 0.95)}) p.drawRoundedRect(block(at).adjusted(1, 1, -1, -1), 3, 3);
        } else {
            const double now = played.isValid() ? played.elapsed() / 1000.0 : 0;
            const bool plays = ticker.isActive();
            const QPointF from = random ? QPointF(0.5, 0.5) : pos;
            const QRectF b = block(plays && effect == Effect::Bounce ? Effect::bounce(from, now) : from);
            if (plays) {
                const Effect::Pose pose = Effect::pose(effect, now, b.translated(-s.topLeft()), s.size());
                p.setClipRect(s);
                p.translate(pose.shift);
                Effect::draw(p, pose, b.center());
            }
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(t.accent));
            p.drawRoundedRect(b, 4, 4);
            p.setBrush(QColor(t.onAccent));
            const QPointF c = b.center();
            p.drawPolygon(QPolygonF{c + QPointF(-4, -5), c + QPointF(-4, 5), c + QPointF(5, 0)});
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return;
        const QRectF b = block(pos);
        // Taken where it was touched; a click elsewhere brings its middle there.
        grab = !random && b.contains(e->position()) ? e->position() - b.topLeft() : QPointF(b.width() / 2, b.height() / 2);
        setCursor(Qt::ClosedHandCursor);
        move(e->position() - grab);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (e->buttons() & Qt::LeftButton) move(e->position() - grab);
    }
    void mouseReleaseEvent(QMouseEvent *) override { setCursor(Qt::OpenHandCursor); }
    void keyPressEvent(QKeyEvent *e) override {
        const QPointF step = e->key() == Qt::Key_Left ? QPointF(-0.05, 0) : e->key() == Qt::Key_Right ? QPointF(0.05, 0)
                           : e->key() == Qt::Key_Up ? QPointF(0, -0.05) : e->key() == Qt::Key_Down ? QPointF(0, 0.05) : QPointF();
        if (step.isNull()) QWidget::keyPressEvent(e);
        else pick(pos + step);
    }

private:
    QRectF screen() const { // stands on the same foot whatever its shape
        const QSizeF s = shape.scaled(192, 108, Qt::KeepAspectRatio);
        return {width() / 2.0 - s.width() / 2, 114 - s.height(), s.width(), s.height()};
    }
    QRectF block(QPointF at) const { // the same shares of the screen as Overlay
        const QRectF s = screen();
        const QSizeF b = s.size() / (size == 0 ? 5 : size == 1 ? 3 : 2);
        return {s.topLeft() + QPointF(at.x() * (s.width() - b.width()), at.y() * (s.height() - b.height())), b};
    }
    void move(QPointF corner) {
        const QRectF s = screen();
        const QSizeF room = s.size() - block(pos).size();
        pick({(corner.x() - s.left()) / room.width(), (corner.y() - s.top()) / room.height()});
    }
    void pick(QPointF at) {
        if (onPick) onPick({std::clamp(at.x(), 0.0, 1.0), std::clamp(at.y(), 0.0, 1.0)});
    }
    QPointF pos{0.5, 0.5}, grab;
    bool random = true;
    int size = 1, effect = 0;
    QTimer ticker;
    QElapsedTimer played;
    Theme t = theme({});
};

// Draws a card: the picture fills it, the name lies over its lower edge, the star is in the corner.
class CardPainter : public QStyledItemDelegate {
public:
    enum Role { Row = Qt::UserRole, Picture, Kind, Fav, Hotkey, NameAlways, Turn };
    Theme t = theme({});
    QSize cell{200, 140};
    QPersistentModelIndex moving; // the card that plays under the mouse
    QImage frame;

    using QStyledItemDelegate::QStyledItemDelegate;
    static QRect star(const QRect &cell) { return {cell.right() - 38, cell.top() + 8, 30, 30}; }
    static QRect plus(const QRect &cell) { return star(cell).translated(-36, 0); } // adds to the series

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return cell; }

    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override {
        const bool hover = o.state & QStyle::State_MouseOver;
        const bool focus = (o.state & QStyle::State_Selected) && (o.state & QStyle::State_HasFocus);
        const bool fav = i.data(Fav).toBool();
        const QString kind = i.data(Kind).toString(), hotkey = i.data(Hotkey).toString();
        const QRectF box = QRectF(o.rect).adjusted(5, 5, -5, -5);
        const QImage img = i == moving && !frame.isNull() ? frame : i.data(Picture).value<QImage>();
        p->save();
        p->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath round;
        round.addRoundedRect(box, 12, 12);
        p->setClipPath(round);
        p->fillRect(box, QColor(t.hover));
        if (img.isNull()) {
            p->drawPixmap(box.center() - QPointF(18, 24), drawIcon(kind == "sound" ? "sounds" : kind == "video" ? "video" : "gif", t.dim, 36));
        } else { // fill the card, cutting what does not fit
            const QSizeF s = QSizeF(img.size()).scaled(box.size(), Qt::KeepAspectRatioByExpanding);
            p->drawImage(QRectF(box.center() - QPointF(s.width() / 2, s.height() / 2), s), img);
        }
        QFont font = o.font;
        font.setPixelSize(13);
        p->setFont(font);
        if (hover || focus || img.isNull() || i.data(NameAlways).toBool()) {
            const QRectF strip(box.left(), box.bottom() - 46, box.width(), 46);
            if (!img.isNull()) {
                QLinearGradient shade(strip.topLeft(), strip.bottomLeft());
                shade.setColorAt(0, QColor(0, 0, 0, 0));
                shade.setColorAt(1, QColor(0, 0, 0, 210));
                p->fillRect(strip, shade);
            }
            p->setPen(img.isNull() ? QColor(t.text) : QColor(Qt::white));
            const QRectF line = strip.adjusted(11, 20, -11, -8);
            p->drawText(line, Qt::AlignLeft | Qt::AlignVCenter, p->fontMetrics().elidedText(i.data(Qt::DisplayRole).toString(), Qt::ElideRight, int(line.width())));
        }
        const auto disc = [&](const QRectF &r) {
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(0, 0, 0, 150));
            p->drawRoundedRect(r, r.height() / 2, r.height() / 2);
        };
        if (hover || fav) {
            const QRect r = star(o.rect);
            disc(r);
            p->drawPixmap(r.topLeft() + QPoint(6, 6), drawIcon("fav", fav ? "#ffd34d" : "#ffffff", 18, fav));
        }
        if (const int turn = i.data(Turn).toInt()) { // its number in the series
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(t.accent));
            p->drawEllipse(plus(o.rect));
            p->setPen(QColor(t.onAccent));
            p->drawText(plus(o.rect), Qt::AlignCenter, QString::number(turn));
        } else if (hover) {
            disc(plus(o.rect));
            p->drawPixmap(plus(o.rect).topLeft() + QPoint(6, 6), drawIcon("plus", "#ffffff", 18));
        }
        if (!hotkey.isEmpty()) {
            const QRectF r(box.left() + 8, box.top() + 7, p->fontMetrics().horizontalAdvance(hotkey) + 18, 24);
            disc(r);
            p->setPen(Qt::white);
            p->drawText(r, Qt::AlignCenter, hotkey);
        }
        p->setClipping(false);
        if (hover || focus) {
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(QColor(t.accent), 2));
            p->drawRoundedRect(box, 12, 12);
        }
        p->restore();
    }
};
