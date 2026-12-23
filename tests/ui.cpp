// Drives the real window: hosts a server, joins, sends a file, sorts cards. With a folder as the
// first argument it also saves a picture of every page there. Uses its own settings and library.
#include "../window.h"
#include <QTemporaryDir>
#include <QtEndian>
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

template <class F> static bool until(F ok, int ms = 5000) {
    QElapsedTimer t;
    t.start();
    while (!ok() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return ok();
}

struct UiTest {
    static int run(const QString &shots) {
        QTemporaryDir tmp;
        const QString gif = tmp.filePath("dot.gif");
        QFile f(gif);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write(QByteArray::fromBase64("R0lGODlhAQABAIAAAP8AAP///yH5BAAAAAAALAAAAAABAAEAAAICRAEAOw=="));
        f.close();

        setLanguage("ru");
        {
            MainWindow big; // closed while maximized: the next start must survive that
            big.showMaximized();
            until([] { return false; }, 100);
        }
        MainWindow w;
        w.showNormal();
        w.resize(1080, 720);
        w.playUrl("https://a.com/x.gif"); // in no channel: refused, not kept for later
        CHECK(w.pending.isEmpty() && w.status->text().contains("канал"));
        w.show();
        const auto shot = [&](const QString &name) {
            until([] { return false; }, 60); // a rebuilt window needs a moment to lay itself out
            if (!shots.isEmpty()) w.grab().save(shots + "/" + name + ".png");
        };
        CHECK(w.pages->currentIndex() == MainWindow::ChannelPage); // first start leads to the channel page
        shot("channel");
        const QSize start = w.size(); // smaller than asked for on a small desktop
        CHECK(w.serverEdit->text().isEmpty() && w.hostBox->isVisible() && !w.joined() && w.outside->isVisible());
        CHECK(until([] { return false; }, 200) || w.pages->currentIndex() == MainWindow::ChannelPage);

        w.createChannel(); // no server yet: says so instead of failing
        CHECK(!w.joined() && w.status->text().contains("Нужен сервер"));

        {
            Server other; // someone holds the port: the channel must not be forgotten because of that
            CHECK(other.listen(Server::DefaultPort));
            w.settings.setValue("server", "ws://localhost:28765");
            w.settings.setValue("channel", "kept");
            w.hostBox->setChecked(true);
            CHECK(!w.server && !w.hostBox->isChecked() && w.settings.value("channel") == "kept");
            w.pending = "https://a.com/x.gif";
            w.leaveChannel();
            CHECK(w.pending.isEmpty()); // or it would play in the next channel
            w.settings.remove("server");
            w.settings.remove("home");
            w.serverEdit->clear();
        }
        w.hostBox->setChecked(true);
        CHECK(w.server);
        w.createChannel(); // one click: a new code, connected, the invite is in the clipboard
        CHECK(until([&] { return w.people == 1; }));
        CHECK(w.channelEdit->text().size() == 12 && QApplication::clipboard()->text().endsWith("#" + w.channelEdit->text()));
        CHECK(w.inside->isVisible() && !w.outside->isVisible() && w.inviteShown->text() == w.invite());
        shot("joined");
        w.hostBox->parentWidget()->show();
        shot("own");
        w.leaveChannel();
        CHECK(!w.joined() && w.outside->isVisible() && w.people == 0);
        w.input->setText(QString("ws://localhost:%1/#ui-test").arg(Server::DefaultPort)); // an invite in the main field
        w.submit(false);
        CHECK(until([&] { return w.people == 1; }) && w.input->text().isEmpty());
        const QString invite = w.invite();
        CHECK(invite.startsWith("ws://") && invite.endsWith("#ui-test"));
        {
            w.settings.setValue("host", false); // the port is taken by w
            MainWindow again; // the next start goes back to the same channel, also on a server nearby
            CHECK(until([&] { return again.people == 2; }));
            w.settings.setValue("host", true);
        }
        CHECK(until([&] { return w.people == 1; }));
        CHECK(!w.acceptInvite("https://example.com/#x") && !w.acceptInvite("wss://example.com/"));

        // My own file goes through the server and comes back as a card that can be played again.
        w.volume->setValue(0);
        w.sendFile(gif, "Точка");
        CHECK(until([&] { return w.library.cards.size() == 1; }));
        Card card = w.library.cards.first();
        CHECK(card.title == "Точка" && card.kind == "gif" && card.url == QUrl::fromLocalFile(gif).toString());
        CHECK(until([&] { return w.items.size() == 1 && w.items.begin()->overlay && w.items.begin()->at >= 0; }));
        w.clearScreen();
        CHECK(w.items.isEmpty());

        w.sendFile(gif, "Точка"); // right after the first one
        CHECK(w.status->text().contains("раза в секунду"));
        until([] { return false; }, 1200);

        // Not playable, and a link without https.
        QFile text(tmp.filePath("a.txt"));
        CHECK(text.open(QIODevice::WriteOnly) && text.write("hello") > 0);
        text.close();
        w.sendFile(text.fileName(), "text");
        CHECK(w.status->text().contains("не GIF"));
        w.playLink("ftp://example.com/a.gif", false);
        CHECK(w.status->text().contains("https"));
        w.playLink("https://example.com/" + QString(4200, 'a'), false); // the server would end the connection
        CHECK(w.status->text().contains("длинная"));

        // Links as people paste them.
        CHECK(MainWindow::isLink("tenor.com/view/cat-gif-1") && MainWindow::isLink(gif) && !MainWindow::isLink("funny cat"));
        CHECK(MainWindow::toUrl("http://a.com/x.gif") == QUrl("https://a.com/x.gif"));
        CHECK(MainWindow::toUrl(" tenor.com/view/1 ") == QUrl("https://tenor.com/view/1"));

        for (const auto &[brand, mime] : {std::pair{"avc1", "video/mp4"}, {"qt  ", "video/mp4"}, {"M4A ", "audio/mp4"}, {"heic", ""}}) {
            const QString got = Fetcher::playableMime(QByteArray(4, '\0') + "ftyp" + brand + QByteArray(100, '\0'));
            if (got != mime) std::printf("%s is taken for %s\n", brand, qPrintable(got));
            CHECK(got == mime);
        }

        if (Fetcher::ytDlpPath().isEmpty()) { // says at once what is missing, so nobody waits
            QString error;
            w.fetcher.get(QUrl("https://youtu.be/x"), false, [&](const Fetcher::Media &m) { error = m.error; });
            CHECK(error.contains("yt-dlp"));
        }

        // What a page is about.
        const QUrl page("https://site.com/p");
        for (const char side : {'\x01', '\x10'}) { // 256 and 4096 pixels: a huge GIF is shown, but does not move
            QByteArray two = QByteArray::fromBase64("R0lGODlhAQABAIAAAP8AAP///yH5BAAAAAAALAAAAAABAAEAAAICRAEAOw==");
            two = two.chopped(1) + two.mid(19);
            two[6] = two[8] = 0;
            two[7] = two[9] = side;
            QPointer<Overlay> o = new Overlay(two, "image/gif", {}, 0, 0, w.screen());
            bool ready = false;
            o->onLoaded = [&] { ready = true; };
            o->load();
            CHECK(until([&] { return ready; }));
            o->begin(0);
            CHECK(o->isVisible() && (o->movie->state() == QMovie::Running) == (side == 1));
            delete o;
        }
        {
            QElapsedTimer t; // a page made to be slow to search must not freeze everyone who gets the link
            t.start();
            Fetcher::mediaFromPage("\"//a.gif?" + QByteArray(".gif?").repeated(20000), page);
            Fetcher::mediaFromPage(QByteArray("<meta name").repeated(100000) + ">" + QByteArray("<meta ").repeated(100000), page);
            Fetcher::mediaFromPage("<meta name" + QByteArray(1000000, ' ') + ">", page);
            CHECK(t.elapsed() < 500);
        }
        const auto pick = [&](const char *html) { return Fetcher::mediaFromPage(html, page).toString(); };
        CHECK(pick(R"(<meta class="x" property="og:image" content="https://m.tenor.com/a.gif"><meta property="og:video" content="https://m.tenor.com/a.mp4">)") == "https://m.tenor.com/a.gif");
        CHECK(pick(R"(<meta property="og:image" content="https://m/a.webp"/><meta property="og:image" content="https://m/a.gif?x=1&amp;y=2"/>)") == "https://m/a.gif?x=1&y=2");
        CHECK(pick(R"(<meta content="http://m/a.jpg" property="og:image"><meta content="http://m/a.mp4" property="og:video">)") == "https://m/a.mp4");
        CHECK(pick(R"(<meta property="og:image" content="/still.jpg"><source src="//cdn.site.com/v.webm">)") == "https://cdn.site.com/v.webm");
        CHECK(pick(R"(<meta property="og:image" content="/still.jpg">)") == "https://site.com/still.jpg");
        CHECK(pick("<html>nothing</html>").isEmpty());

        // Dropping a file sends it; so does a bare picture, of which a copy is kept until the card goes.
        QMimeData drop;
        drop.setUrls({QUrl::fromLocalFile(gif)});
        CHECK(w.take(&drop) && w.sinceSent.elapsed() < 500);
        until([] { return false; }, 1200);
        w.clearScreen();
        QImage red(20, 20, QImage::Format_RGB32);
        red.fill(Qt::red);
        QMimeData image;
        image.setImageData(red);
        CHECK(w.take(&image));
        CHECK(until([&] { return w.library.cards.size() == 2; }));
        const Card kept = w.library.cards.first();
        CHECK(kept.url != card.url && QFile::exists(QUrl(kept.url).toLocalFile()));
        w.clearScreen();
        w.change(kept, [](Card &k) { k.played = 0; });
        CHECK(!QFile::exists(QUrl(kept.url).toLocalFile()) && QFile::exists(gif));
        until([] { return false; }, 1200);

        // Favourites and folders.
        w.library.folders << "Мемы";
        w.change(card, [](Card &k) { k.fav = true; k.folder = "Мемы"; k.title = "Моя точка"; });
        w.open("folder:Мемы");
        CHECK(w.shown.size() == 1 && w.list->item(0)->text() == "Моя точка" && w.list->item(0)->data(CardPainter::Fav).toBool());
        w.open("recent");
        w.kinds->button(3)->click(); // sounds only
        CHECK(w.shown.isEmpty());
        w.kinds->button(0)->click();
        shot("recent");

        // The star on a card, and the card under the mouse.
        const auto click = [&](QPoint at) {
            for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent e(type, at, w.list->viewport()->mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(w.list->viewport(), &e);
            }
            until([] { return false; }, 50);
        };
        CHECK(w.list->count() == 1);
        click(CardPainter::star(w.list->visualItemRect(w.list->item(0))).center());
        CHECK(!w.library.find(card.url)->fav && w.items.isEmpty()); // the star does not play
        click(CardPainter::star(w.list->visualItemRect(w.list->item(0))).center());
        CHECK(w.library.find(card.url)->fav);
        w.cardPainter->moving = w.list->model()->index(0, 0);
        w.startPreview();
        CHECK(until([&] { return !w.cardPainter->frame.isNull(); }, 1000));
        w.stopPreview();
        CHECK(!w.movie && w.cardPainter->frame.isNull());
        click(w.list->visualItemRect(w.list->item(0)).center());
        CHECK(until([&] { return !w.items.isEmpty(); }));
        w.clearScreen();
        CHECK(MainWindow::previewUrl("https://media.tenor.com/DimrKSoVMfoAAAAd/cat.gif") == QUrl("https://media.tenor.com/DimrKSoVMfoAAAAM/cat.gif"));
        CHECK(MainWindow::previewUrl("https://media.tenor.com/6pEstueWz_wAAAAi/eye.gif") == QUrl("https://media.tenor.com/6pEstueWz_wAAAAj/eye.gif"));
        CHECK(MainWindow::previewUrl("https://media1.giphy.com/media/v1.x/ID/giphy-downsized.gif?cid=1") == QUrl("https://media1.giphy.com/media/v1.x/ID/200w.gif"));
        CHECK(MainWindow::previewUrl("https://example.com/a.gif").isEmpty());
        w.input->setText("кот");
        CHECK(w.playButton->text() == "Найти");
        w.input->setText("https://a.com/x.gif");
        CHECK(w.playButton->text() == "▶ Play");
        w.input->clear();
        w.typing.stop();

        // Mine is only on the friends' screens and moves with the little screen; a friend's one I move here.
        until([] { return false; }, 1200);
        Client pal, third;
        QPointF palSees;
        int palStopped = 0, palId = 0, palGot = 0, thirdGot = 0;
        pal.me = {0, "Лена", {1000, 1000}};
        pal.onPrepare = [&](const Play &p) { p.mine ? void(palId = p.id) : void(++palGot); pal.ready(p.id); };
        pal.onMove = [&](int, QPointF p) { palSees = p; };
        pal.onStop = [&](int) { ++palStopped; };
        third.onPrepare = [&](const Play &p) { if (!p.mine) ++thirdGot; third.ready(p.id); };
        const QUrl here(QString("ws://localhost:%1").arg(Server::DefaultPort));
        pal.open(here, "ui-test");
        CHECK(until([&] { return w.people == 2; }));
        third.open(here, "ui-test");
        CHECK(until([&] { return w.people == 3; }));
        CHECK(w.friendBox->count() == 3 && w.friendBox->itemText(1) == "Экран: Лена" && w.friendBox->itemText(2) == "Экран: Друг 2" && w.look(false).to == 0);
        w.friendBox->setCurrentIndex(1);
        CHECK(w.look(false).to == w.client.others[0].id && w.screenPicker->shape == QSizeF(1000, 1000));
        shot("friend");
        w.sendFile(gif, "Моя");
        CHECK(until([&] { return w.items.size() == 1 && w.items.begin()->at >= 0; }));
        until([] { return false; }, 500);
        CHECK(palGot == 1 && thirdGot == 0); // only the chosen one
        CHECK(!w.items.begin()->overlay->isVisible() && !w.grip.isVisible());
        w.screenPicker->onPick({0.5, 0.25});
        CHECK(until([&] { return (palSees - QPointF(0.5, 0.25)).manhattanLength() < 0.001; }));
        pal.me.name = "Лена 2";
        pal.introduce();
        CHECK(until([&] { return w.friendBox->currentText() == "Экран: Лена 2"; }));

        QFile again(gif);
        CHECK(again.open(QIODevice::ReadOnly));
        const QByteArray dot = again.readAll();
        pal.sendFile(dot, "Друга", {});
        CHECK(until([&] { return w.items.contains(palId) && w.items[palId].overlay && w.items[palId].overlay->isVisible(); }));
        CHECK(w.items[palId].overlay->tag == "Лена 2" && w.status->text().contains("Лена 2: Друга")); // three people: it says whose it is
        w.activateWindow();
        CHECK(until([&] { return w.grip.isVisible(); }));
        const auto touch = [&](QEvent::Type type, QPointF at, Qt::MouseButton button = Qt::LeftButton) {
            QMouseEvent e(type, at, at, type == QEvent::MouseMove ? Qt::NoButton : button, type == QEvent::MouseButtonRelease ? Qt::NoButton : button, Qt::NoModifier);
            QApplication::sendEvent(&w.grip, &e);
        };
        Overlay *theirs = w.items[palId].overlay;
        const QSize scr = theirs->onScreen()->size();
        palSees = {};
        touch(QEvent::MouseButtonPress, theirs->where().center());
        const QPoint hold = theirs->where().center() - theirs->where().topLeft();
        touch(QEvent::MouseMove, QPoint(100, 50) + hold);
        CHECK((theirs->where().topLeft() - QPoint(100, 50)).manhattanLength() <= 2 && w.grip.dragging());
        touch(QEvent::MouseMove, QPointF(5000, 5000)); // stops at the edge
        touch(QEvent::MouseButtonRelease, QPointF(5000, 5000));
        CHECK(!w.grip.dragging() && theirs->where().bottomRight() == QPoint(scr.width() - 1, scr.height() - 1));
        CHECK(w.grip.mask().contains(theirs->where().center()) && !w.grip.mask().contains(QPoint(5, 5)));
        until([] { return false; }, 200);
        CHECK(palSees.isNull()); // stays between me and my screen
        pal.move(palId, {0, 1});
        CHECK(until([&] { return theirs->where().topLeft() == QPoint(0, scr.height() - theirs->height()); }));
        touch(QEvent::MouseButtonPress, theirs->where().center(), Qt::RightButton); // does not take it away
        until([] { return false; }, 200);
        CHECK(w.items.contains(palId) && !w.grip.dragging());
        pal.stop(palId);
        CHECK(until([&] { return w.items.size() == 1 && !w.grip.isVisible(); }) && palStopped == 0);

        // A sound (a video is the same) is paused and moved by the one who sent it, for everyone.
        QByteArray wav("RIFF____WAVEfmt \x10\0\0\0\1\0\1\0\x40\x1f\0\0\x80\x3e\0\0\2\0\x10\0data____", 44);
        const quint32 length = 8000 * 2 * 20; // 20 s of silence
        qToLittleEndian(length + 36, wav.data() + 4);
        qToLittleEndian(length, wav.data() + 40);
        wav += QByteArray(length, '\0');
        CHECK(!w.player->isVisible());
        until([] { return false; }, 1200);
        pal.sendFile(wav, "Звук друга", {});
        CHECK(until([&] { return w.items.contains(palId) && w.items[palId].overlay && w.items[palId].overlay->seekable(); }));
        Overlay *sound = w.items[palId].overlay;
        CHECK(sound->duration() == 20000 && !sound->paused());
        pal.seek(palId, true, 7000);
        CHECK(until([&] { return sound->paused() && qAbs(sound->position() - 7000) < 300; }));
        until([] { return false; }, 400);
        CHECK(!w.player->isVisible() && qAbs(sound->position() - 7000) < 300); // it stands still; only its sender has the buttons
        pal.seek(palId, false, 12000);
        CHECK(until([&] { return !sound->paused() && sound->position() > 12000; }));
        pal.stop(palId);
        CHECK(until([&] { return !w.items.contains(palId); }));
        const QString mySound = tmp.filePath("my.wav");
        QFile keep(mySound);
        CHECK(keep.open(QIODevice::WriteOnly) && keep.write(wav) == wav.size());
        keep.close();
        bool palHeld = false;
        qint64 palAt = -1;
        pal.onSeek = [&](int, bool p, qint64 ms) { palHeld = p; palAt = ms; };
        w.sendFile(mySound, "Мой звук");
        CHECK(until([&] { return w.player->isVisible(); }));
        w.pauseButton->click();
        CHECK(until([&] { return palHeld && palAt >= 0; }) && w.playing()->paused());
        w.seekBar->setValue(15000);
        CHECK(until([&] { return palHeld && palAt == 15000 && w.seekTime->text() == "0:15 / 0:20"; }));
        shot("player");
        w.pauseButton->click();
        CHECK(until([&] { return !palHeld && palAt >= 14900; }));
        CHECK(until([&] { return !w.playing() && !w.player->isVisible(); }, 9000)); // plays to its end

        // The friend's screen in the little one, and mine in theirs.
        w.friendBox->setCurrentIndex(1);
        CHECK(w.friendHint->isVisible() && w.screenPicker->picture.isNull());
        int palWatched = 0, palPictures = 0;
        QImage palPicture;
        pal.onWatched = [&](int n) { palWatched = n; };
        pal.onScreen = [&](int, const QByteArray &d) { palPicture = ScreenSource::read(d); ++palPictures; };
        pal.me.share = true;
        pal.introduce();
        CHECK(until([&] { return palWatched == 1; }) && !w.friendHint->isVisible());
        QImage view(480, 480, QImage::Format_RGB32);
        view.fill(QColor(20, 90, 160));
        QByteArray jpeg;
        QBuffer out(&jpeg);
        out.open(QIODevice::WriteOnly);
        CHECK(view.save(&out, "JPG"));
        pal.sendScreen(jpeg);
        CHECK(until([&] { return w.screenPicker->picture.size() == view.size(); }));
        shot("screen");
        w.hide(); // nobody looks at a hidden window
        CHECK(until([&] { return palWatched == 0; }) && w.screenPicker->picture.isNull());
        w.show();
        CHECK(until([&] { return palWatched == 1; }));
        CHECK(ScreenSource::read("not a picture").isNull());

        CHECK(!w.client.me.share && !w.shareBox->isChecked()); // never on by itself
        pal.watch(pal.others[0].id);
        until([] { return false; }, 700);
        CHECK(palPictures == 0);
        w.shareBox->setChecked(true);
        CHECK(until([&] { return w.watchers == 1 && palPictures >= 2; }) && w.shareButton->isVisible() && w.shareButton->text().contains("1"));
        CHECK(!palPicture.isNull() && std::max(palPicture.width(), palPicture.height()) == ScreenSource::Side);
        std::printf("my screen arrives as %dx%d\n", palPicture.width(), palPicture.height());
        if (!shots.isEmpty()) palPicture.save(shots + "/shared.png");
        w.shareBox->setChecked(false);
        until([] { return false; }, 300);
        palPictures = 0;
        until([] { return false; }, 1200);
        CHECK(palPictures == 0 && w.watchers == 0 && !w.shareButton->isVisible() && !w.settings.contains("share"));

        pal.close(); // the chosen one leaves: the choice goes back to everyone, and the window says so
        CHECK(until([&] { return w.people == 2; }) && w.look(false).to == 0 && w.status->text().contains("вышел"));
        thirdGot = palStopped = 0;
        third.onStop = [&](int) { ++palStopped; };
        w.clearScreen();
        until([] { return false; }, 1000);
        for (int i = 0; i < 5; ++i) { // no time limit: the fifth takes the place of the first
            w.sendFile(gif, "Моя");
            until([] { return false; }, 1150);
        }
        CHECK(w.items.size() == MainWindow::MaxOnScreen && thirdGot == 5 && palStopped >= 1);
        w.clearScreen();
        CHECK(until([&] { return w.items.isEmpty() && palStopped >= 5; }));
        until([] { return false; }, 1200);

        // A series: one after another, the next takes the place of the one before, a broken file is passed over.
        QList<int> cameIds, goneIds;
        third.onPrepare = [&](const Play &p) { if (!p.mine) cameIds << p.id; third.ready(p.id); };
        third.onStop = [&](int id) { goneIds << id; };
        const QString red2 = tmp.filePath("red.png"), blue = tmp.filePath("blue.png");
        CHECK(red.save(red2) && red.save(blue));
        const auto fileCard = [](const QString &path) { return Card{QUrl::fromLocalFile(path).toString(), QFileInfo(path).fileName(), "gif"}; };
        for (const QString &path : {gif, tmp.filePath("missing.gif"), red2}) w.toggleInSeries(fileCard(path));
        w.toggleInSeries(fileCard(blue));
        w.toggleInSeries(fileCard(blue)); // changed my mind
        w.open("recent");
        CHECK(w.series.size() == 3 && w.seriesButton->isVisible() && w.seriesButton->text().contains("3") && w.seriesClear->isVisible());
        shot("series");
        w.effectBox->setCurrentIndex(Effect::Hop);
        CHECK(w.look(false).effect == Effect::Hop && w.effectBox->count() == Effect::Count);
        w.effectBox->setCurrentIndex(0);
        QElapsedTimer took;
        took.start();
        w.seriesButton->click();
        CHECK(until([&] { return cameIds.size() == 1 && w.seriesNow == cameIds[0]; }) && !w.seriesClear->isVisible());
        shot("series-plays");
        CHECK(until([&] { return cameIds.size() == 2 && w.seriesNow == cameIds[1]; }, 8000) && took.elapsed() > MainWindow::SeriesGifMs);
        CHECK(until([&] { return goneIds == cameIds; }, 8000) && until([&] { return w.items.isEmpty() && w.seriesAt < 0; }));
        CHECK(cameIds.size() == 2 && w.series.size() == 3 && w.seriesButton->text().contains("▶"));
        until([] { return false; }, 1200);
        w.seriesButton->click(); // again, and Esc stops all of it
        CHECK(until([&] { return w.seriesNow > 0; }));
        w.clearScreen();
        until([] { return false; }, 1500);
        CHECK(w.items.isEmpty() && w.seriesAt < 0 && cameIds.size() == 3);
        goneIds.clear();
        w.seriesButton->click();
        w.seriesButton->click(); // stopped before the server has answered
        CHECK(until([&] { return cameIds.size() == 4 && goneIds == cameIds.mid(3); }) && w.items.isEmpty());
        until([] { return false; }, 1200);
        w.seriesButton->click();
        CHECK(until([&] { return w.seriesNow > 0; }));
        w.removeLast(); // the series goes on with the next one
        CHECK(until([&] { return w.seriesNow > 0 && cameIds.size() == 6; }, 4000));
        w.clearScreen();
        until([] { return false; }, 1200);
        w.seriesClear->click();
        CHECK(w.series.isEmpty() && !w.seriesButton->isVisible());
        third.close();
        CHECK(until([&] { return w.people == 1; }));

        // The commands behind the new keys.
        until([] { return false; }, 1200);
        w.playAgain();
        CHECK(until([&] { return w.items.size() == 1; }));
        const QString lastUrl = w.library.view("recent").first().url;
        w.removeLast();
        CHECK(w.items.isEmpty());
        w.removeLast(); // nothing left: nothing happens
        w.playRandom("нет такой");
        CHECK(w.items.isEmpty() && w.status->text().contains("нет такой"));
        w.change(fileCard(blue), [](Card &k) { k.folder = "Мемы"; });
        until([] { return false; }, 1200);
        w.playRandom("Мемы"); // two cards there, never the one that was last
        CHECK(until([&] { return w.items.size() == 1 && w.library.view("recent").first().url != lastUrl; }));
        w.clearScreen();
        const QString shell = MainWindow::command({"--random", "a'b \"c\""}, false), niri = MainWindow::command({"--random", "a \"c\""}, true);
        const bool quoted = shell.endsWith(R"( '--random' 'a'\''b "c"')") && niri.endsWith(R"( "--random" "a \"c\""; })"); // outside CHECK: MSVC cannot print such text
        CHECK(quoted);
        w.settings.setValue("keys/again", "F7");
        w.change(card, [](Card &k) { k.hotkey = "F7"; });
        w.freeKeys("F7"); // one key does one thing
        CHECK(!w.settings.contains("keys/again") && w.library.find(card.url)->hotkey.isEmpty());

        // Every effect draws something, and the mouse finds the GIF that flies around.
        for (int e = 1; e < Effect::Count; ++e) {
            Look l;
            l.pos = {0.5, 0.5};
            l.effect = e;
            QFile picture(red2);
            CHECK(picture.open(QIODevice::ReadOnly));
            QPointer<Overlay> o = new Overlay(picture.readAll(), "image/png", l, 0, 0, w.screen());
            int told = 0;
            QRect first;
            o->onPlaced = [&] { ++told; };
            o->load();
            until([] { return false; }, 20);
            o->begin(0);
            CHECK(o->isVisible());
            first = o->where();
            until([] { return false; }, 1000);
            const QImage seen = o->grab().toImage();
            CHECK(seen.pixelColor(seen.rect().center()).red() > 200);
            CHECK((e == Effect::Bounce) == (o->where() != first && told > 3));
            CHECK(o->ticker.isActive() == Effect::lasts(e));
            if (e == Effect::Bounce) {
                o->moveTo({0, 0}); // dragged there: goes on from there
                CHECK(o->where().topLeft().manhattanLength() < 20);
            }
            delete o;
        }
        w.settings.setValue("random", true);
        w.showPlace();
        w.open("recent");

        // Search answers.
        w.found = MainWindow::parseGiphy(R"({"data":[
            {"title":"Cat","images":{"original":{"url":"https://media.giphy.com/o.gif"},"downsized":{"url":"https://media.giphy.com/d.gif"},"fixed_width_still":{"url":"https://media.giphy.com/s.gif"}}},
            {"title":"No small one","images":{"original":{"url":"https://media.giphy.com/o2.gif"}}},
            {"title":"Bad","images":{"original":{"url":"file:///etc/passwd"}}}]})");
        CHECK(w.found.size() == 2 && w.found[0].url.endsWith("d.gif") && w.found[1].url.endsWith("o2.gif"));
        CHECK(MainWindow::parseGiphy("not json").isEmpty());
        CHECK(MainWindow::tenorSearch(" Funny  cat! ", false) == QUrl("https://tenor.com/search/funny-cat-gifs"));
        CHECK(MainWindow::tenorSearch("кот", true).toString(QUrl::FullyEncoded) == "https://tenor.com/search/%D0%BA%D0%BE%D1%82-gifs?format=stickers");
        CHECK(MainWindow::tenorSearch("!!!", false).isEmpty());
        w.found = MainWindow::parseTenor(R"(<figure class="UniversalGifListItem clickable"><a href="/view/x-1"><div class="Gif"><picture><source srcset="https://media.tenor.com/DimrKSoVMfoAAAP1/a.mp4 244w"><img src="https://media.tenor.com/DimrKSoVMfoAAAAM/cat-memes.gif" width="180" alt="it&#039;s a cat" loading="lazy"></picture></div></a></figure>
<figure class="UniversalGifListItem clickable"><a href="/view/y-2"><div class="Sticker"><img src="https://media.tenor.com/6pEstueWz_wAAAAm/side-eye.webp" width="180" alt="eye" loading="lazy"></div></a></figure><figure class="other"></figure>)");
        CHECK(w.found.size() == 2 && w.found[0].title == "it's a cat");
        CHECK(w.found[0].url == "https://media.tenor.com/DimrKSoVMfoAAAAd/cat-memes.gif");
        CHECK(w.found[0].thumb == "https://media.tenor.com/DimrKSoVMfoAAAAN/cat-memes.png");
        CHECK(w.found[1].url == "https://media.tenor.com/6pEstueWz_wAAAAi/side-eye.gif");
        CHECK(MainWindow::parseTenor("<html></html>").isEmpty());
        CHECK(MainWindow::tenorSearch("", false) == QUrl("https://tenor.com/")); // no words: what is popular
        const auto site = MainWindow::parseGiphySite(R"(<script>self.__next_f.push([1,"5:{\"initialGifs\":[{\"title\":\"A ] \\\"cat\\\"\",\"tags\":[\"x\"],\"images\":{\"original\":{\"url\":\"https://media.giphy.com/o.gif\"},\"downsized\":{\"url\":\"https://media.giphy.com/d.gif\"},\"fixed_width_still\":{\"url\":\"https://media.giphy.com/s.gif\"}}}],\"more\":[1]}\n"])</script>)");
        CHECK(site.size() == 1 && site[0].title == "A ] \"cat\"" && site[0].url.endsWith("d.gif") && site[0].thumb.endsWith("s.gif"));
        CHECK(MainWindow::parseGiphySite("").isEmpty() && MainWindow::parseGiphySite("{\\\"initialGifs\\\":[{").isEmpty());
        CHECK(MainWindow::giphySite("Funny cat!", "stickers") == QUrl("https://giphy.com/search/funny-cat-stickers") && MainWindow::giphySite("!!!", "gifs").isEmpty());
        const auto clips = MainWindow::parseGiphy(R"({"data":[{"title":"Clip","images":{"original":{"url":"https://media.giphy.com/o.gif"}},"video":{"assets":{"source":{"url":"https://media.giphy.com/v/source.mp4"},"4k":{"url":"https://media.giphy.com/v/giphy4k.mp4"},"480p":{"url":"https://media.giphy.com/media/v/giphy480p.mp4?cc=en"}}}}]})");
        CHECK(clips.size() == 1 && clips[0].kind == "video" && clips[0].url.contains("480p") && MainWindow::previewUrl(clips[0].url) == QUrl("https://media.giphy.com/media/v/200w.gif"));
        const auto sounds = MainWindow::parseSounds(R"h(<button onclick="play('/media/sounds/vine-boom.mp3', 'loader-1', 'x')"></button><a href="/en/instant/x/" class="instant-link link-secondary">VINE &amp; BOOM</a><button onclick="play('//evil.com/a.mp3')">)h");
        CHECK(sounds.size() == 1 && sounds[0].url == "https://www.myinstants.com/media/sounds/vine-boom.mp3" && sounds[0].title == "VINE & BOOM" && sounds[0].kind == "sound");
        CHECK(MainWindow::soundSearch("a&b").toString(QUrl::FullyEncoded).endsWith("?name=a%26b"));
        w.found.clear();
        w.open("search");
        ++w.searchId; // no network in this test: drop the answer
        shot("search");

        if (qEnvironmentVariableIsSet("GIFPARTY_LIVE")) { // the real sites; not in CI, where a network hiccup would fail the build
            w.input->clear();
            w.search();
            CHECK(until([&] { return w.found.size() > 10 && w.webThumbs.size() > 9; }, 15000));
            until([] { return false; }, 1500);
            shot("popular");
            w.cardPainter->moving = w.list->model()->index(1, 0);
            w.startPreview();
            CHECK(until([&] { return !w.cardPainter->frame.isNull(); }, 10000));
            const QPointF at = w.list->visualItemRect(w.list->item(1)).center();
            QHoverEvent hover(QEvent::HoverMove, at, w.list->viewport()->mapToGlobal(at), at);
            QApplication::sendEvent(w.list->viewport(), &hover);
            shot("hover");
            w.stopPreview();
            for (const char *words : {"funny cat", "кот"}) {
                w.found.clear();
                w.input->setText(words);
                w.submit(false);
                CHECK(until([&] { return w.found.size() > 10 && w.webThumbs.contains(w.found[5].thumb); }, 15000));
            }
            until([] { return false; }, 1500);
            shot("live");
            w.playRow(w.list->item(0));
            CHECK(until([&] { return w.items.size() == 1 && w.items.begin()->overlay && w.items.begin()->at >= 0; }, 20000));
            w.clearScreen();
            w.wanted->button(MainWindow::Stickers)->click();
            CHECK(until([&] { return !w.found.isEmpty() && w.found[0].url.contains("AAAAi"); }, 15000));
            until([] { return false; }, 1200);
            for (const char *words : {"", "кот", "funny cat"}) { // what happens when Tenor does not answer
                w.found.clear();
                w.ask(words, {MainWindow::GiphySite}, ++w.searchId);
                CHECK(until([&] { return w.found.size() > 8 && w.found[0].url.contains("giphy.com"); }, 15000));
                CHECK(w.heading->text().contains("GIPHY"));
            }
            until([] { return false; }, 1500);
            shot("giphy");
            for (int thing : {MainWindow::Clips, MainWindow::Sounds}) {
                w.input->clear();
                w.wanted->button(thing)->click();
                CHECK(until([&] { return w.found.size() > 8 && w.found[0].kind == (thing == MainWindow::Clips ? "video" : "sound"); }, 15000)); // popular
                for (const char *words : {"кот", "cat"}) {
                    w.found.clear();
                    w.input->setText(words);
                    w.submit(false);
                    CHECK(until([&] { return w.found.size() > 8; }, 15000));
                }
                until([] { return false; }, 1200);
                shot(thing == MainWindow::Clips ? "clips" : "sounds");
                w.playRow(w.list->item(0));
                CHECK(until([&] { return w.playing(); }, 20000));
                std::printf("%s plays, %lld ms\n", qPrintable(w.found[0].kind), (long long)w.playing()->duration());
                w.clearScreen();
            }
            w.wanted->button(MainWindow::Gifs)->setChecked(true);
            until([] { return false; }, 1200);
            std::printf("live search OK\n");
        }

        CHECK(w.look(false).pos == QPointF(-1, -1) && w.randomSpot->isChecked());
        const auto mouse = [&](QEvent::Type type, QPointF at) {
            QMouseEvent e(type, at, w.screenPicker->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(w.screenPicker, &e);
        };
        const QPointF middle(w.screenPicker->width() / 2.0, 60);
        mouse(QEvent::MouseButtonPress, middle); // the middle of the little screen
        CHECK(!w.randomSpot->isChecked() && (w.look(false).pos - QPointF(0.5, 0.5)).manhattanLength() < 0.01);
        mouse(QEvent::MouseMove, middle + QPointF(16, -9)); // an eighth of the free room (128 x 72) each way
        CHECK((w.look(false).pos - QPointF(0.625, 0.375)).manhattanLength() < 0.01);
        shot("dragged");
        mouse(QEvent::MouseMove, middle + QPointF(900, 900)); // never leaves the screen
        mouse(QEvent::MouseButtonRelease, middle + QPointF(900, 900));
        CHECK(w.look(false).pos == QPointF(1, 1));
        w.randomSpot->click();
        CHECK(w.look(false).pos == QPointF(-1, -1));
        w.randomSpot->click(); // back to where it was left
        CHECK(w.look(false).pos == QPointF(1, 1));
        mouse(QEvent::MouseButtonPress, middle + QPointF(70, 40)); // taking it does not make it jump
        CHECK(w.look(false).pos == QPointF(1, 1));
        mouse(QEvent::MouseMove, middle + QPointF(30, 20));
        w.themeBox->setCurrentIndex(1);
        w.open("settings");
        QElapsedTimer rebuilt;
        rebuilt.start();
        CHECK(until([&] { return w.themeBox->currentIndex() == 1 && w.centralWidget()->isVisible() && w.centralWidget()->size() == w.size(); }));
        CHECK(w.size() == start && w.minimumSizeHint().height() < 640); // nothing made it grow
        until([] { return false; }, 100);
        shot("settings");
        std::printf("rebuilt in %lld ms, smallest window %dx%d\n", (long long)rebuilt.elapsed(), w.minimumSizeHint().width(), w.minimumSizeHint().height());
        w.open("recent");
        shot("daylight");

        w.say("x");
        w.rebuild();
        CHECK(w.status->text().contains("x")); // what was said stays

        // Another language: the window is rebuilt, the connection and the server stay.
        for (int i : {1, 2}) {
            w.open("settings");
            w.languageBox->setCurrentIndex(i);
            CHECK(until([&] { return w.side->topLevelItem(1)->text(0) == (i == 1 ? "Recent" : "Недавні"); }));
            shot(i == 1 ? "english" : "ukrainian");
            CHECK(w.people == 1 && w.server && w.hostBox->isChecked());
            CHECK(w.channelButton->text() == (i == 1 ? "In channel: 1" : "У каналі: 1"));
            CHECK(w.channelEdit->text() == "ui-test" && w.settings.value("language") == (i == 1 ? "en" : "uk"));
        }

        // The server goes away: nothing stays on screen, and the window says so.
        until([] { return false; }, 1200);
        w.sendFile(gif, "Точка");
        CHECK(until([&] { return !w.items.isEmpty(); }));
        w.hostBox->setChecked(false);
        CHECK(until([&] { return w.people == 0; }));
        CHECK(w.items.isEmpty() && !w.joined() && w.serverEdit->text().isEmpty());
        if (qEnvironmentVariableIsSet("GIFPARTY_LIVE")) { // the usual server, as a newcomer meets it
            w.serverEdit->setText(qEnvironmentVariable("GIFPARTY_LIVE"));
            w.createChannel();
            CHECK(until([&] { return w.people == 1; }, 10000) && w.home().startsWith("wss://") && w.invite().startsWith("wss://"));
            until([] { return false; }, 1200);
            w.sendFile(gif, "Точка");
            CHECK(until([&] { return !w.items.isEmpty() && w.items.begin()->overlay && w.items.begin()->at >= 0; }, 10000));
            w.leaveChannel();
            std::printf("live server OK\n");
        }
        std::printf("OK\n");
        return 0;
    }
};

int main(int argc, char **argv) {
    qputenv("QT_FFMPEG_PROTOCOL_WHITELIST", "data");
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("gifparty-test");
    QCoreApplication::setApplicationName("gifparty-test");
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    app.setQuitOnLastWindowClosed(false);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QFile::remove(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/library.json");
    return UiTest::run(argc > 1 ? argv[1] : "");
}
