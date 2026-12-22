#pragma once
#include "fetch.h"
#include "hotkeys.h"
#include "library.h"
#include "net.h"
#include "overlay.h"
#include "screen.h"
#include "update.h"
#include "theme.h"
#include "widgets.h"
#include <QApplication>
#include <QButtonGroup>
#include <QCache>
#include <QCheckBox>
#include <QClipboard>
#include <QBuffer>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMimeData>
#include <QMovie>
#include <QKeySequenceEdit>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QTextDocumentFragment>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrlQuery>

class MainWindow : public QMainWindow {
    friend struct UiTest;

public:
    static constexpr int MaxOnScreen = 4;
    static constexpr int SeriesGifMs = 4000;       // a GIF in a series, then the next one is sent
    static constexpr int SeriesPatienceMs = 20000; // for one that does not load
    enum Page { CardsPage, SettingsPage, ChannelPage };

    MainWindow() {
        setWindowTitle("GIF Party");
        setWindowIcon(QIcon(":/gifparty.svg"));
        resize(1080, 720);
        restoreGeometry(settings.value("geometry").toByteArray());
        setAcceptDrops(true);
        typing.setSingleShot(true);
        typing.setInterval(600);
        connect(&typing, &QTimer::timeout, this, [this] {
            const auto length = input->text().trimmed().size();
            if (!isLink(input->text()) && (length > 1 || (!length && view == "search"))) search();
        });
        hovering.setSingleShot(true);
        hovering.setInterval(150); // not for every card the mouse passes over
        grip.onDrag = [this](int id, QPoint corner) {
            if (items.contains(id) && items[id].overlay) moveGif(id, items[id].overlay->posFor(corner));
            if (!grip.dragging()) coverGifs();
        };
        moveTimer.setSingleShot(true);
        moveTimer.setInterval(33);
        connect(&moveTimer, &QTimer::timeout, this, [this] { sendMoves(); });
        seriesTimer.setSingleShot(true);
        connect(&seriesTimer, &QTimer::timeout, this, [this] { nextInSeries(); });
        playerTimer.setInterval(250);
        connect(&playerTimer, &QTimer::timeout, this, [this] { showPlayer(); });
        playerTimer.start();
        connect(&hovering, &QTimer::timeout, this, [this] { startPreview(); });
        updater.onChange = [this] { showUpdate(); };
        updater.onSay = [this](const QString &text) { say(text); };
        source.onPicture = [this](const QByteArray &jpeg) { client.sendScreen(jpeg); };
        source.onRefused = [this] {
            shareScreen(false);
            say(T("Система не дала показать экран", "The system did not allow showing the screen", "Система не дозволила показати екран"));
        };
        buildUi();
        connectClient();
        registerHotkeys();
        const bool newcomer = channelEdit->text().isEmpty() && library.cards.isEmpty();
        open(newcomer ? "channel" : library.cards.isEmpty() ? "search" : "recent");

        connect(new QShortcut(QKeySequence("Esc"), this), &QShortcut::activated, this, [this] { clearScreen(); });
        auto *closeAll = new QShortcut(QKeySequence("Ctrl+Shift+Backspace"), this);
        connect(closeAll, &QShortcut::activated, this, [this] { clearScreen(); });

        if (settings.value("host").toBool()) hostBox->setChecked(true);
        if (!channelEdit->text().isEmpty()) join();
    }
    ~MainWindow() {
        settings.setValue("geometry", saveGeometry());
        stopPreview();
        client.onPeers = client.onWatched = nullptr;
        clearScreen();
    }

    // A link from the command line or from a second copy of the program.
    void playUrl(const QString &url) {
        if (!people) { // still connecting: play as soon as we are in
            pending = url;
            return;
        }
        if (const Card *c = library.find(url)) playCard(*c);
        else playLink(url, false);
    }
    // Once more what I sent last.
    void playAgain() {
        const auto recent = library.view("recent");
        if (recent.isEmpty()) return say(T("Ты ещё ничего не отправлял", "You have not sent anything yet", "Ти ще нічого не надсилав"));
        playUrl(recent.first().url);
    }
    // Takes the newest of mine off the friends' screens. What friends sent is not taken away one by one.
    void removeLast() {
        int last = 0;
        for (auto it = items.cbegin(); it != items.cend(); ++it) if (it->play.mine) last = std::max(last, it.key());
        if (last) removeGif(last);
    }
    // A folder of the library; empty: the favourites.
    void playRandom(const QString &folder) {
        QList<Card> cards = library.view(folder.isEmpty() ? QString("fav") : "folder:" + folder);
        if (cards.isEmpty()) return say(T("Там пусто: ", "Nothing there: ", "Там порожньо: ") + (folder.isEmpty() ? T("Избранное", "Favourites", "Обране") : folder));
        const auto recent = library.view("recent");
        if (cards.size() > 1 && !recent.isEmpty()) cards.removeIf([&](const Card &c) { return c.url == recent.first().url; }); // not the same twice in a row
        playUrl(cards[QRandomGenerator::global()->bounded(cards.size())].url);
    }
    void clearScreen() {
        endSeries(false);
        const auto old = std::exchange(items, {});
        for (auto it = old.begin(); it != old.end(); ++it) {
            if (it->play.mine) client.stop(it.key()); // mine go from everyone's screen
            delete it->overlay.data();
        }
        fetcher.abortAll();
        coverGifs();
    }
    Updater updater; // started by main()
    void bringUp() {
        showNormal();
        raise();
        activateWindow();
    }

protected:
    void changeEvent(QEvent *e) override {
        QMainWindow::changeEvent(e);
        if (e->type() == QEvent::ActivationChange) coverGifs();
        if (e->type() == QEvent::WindowStateChange) showFriend();
    }
    void showEvent(QShowEvent *e) override {
        QMainWindow::showEvent(e);
        showFriend();
    }
    void hideEvent(QHideEvent *e) override {
        QMainWindow::hideEvent(e);
        showFriend();
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        const auto *m = e->mimeData();
        if (m->hasUrls() || m->hasHtml() || m->hasText() || m->hasImage()) {
            e->acceptProposedAction();
            dropHint->setGeometry(centralWidget()->rect().adjusted(16, 16, -16, -16));
            dropHint->show();
            dropHint->raise();
        }
    }
    void dragLeaveEvent(QDragLeaveEvent *) override { dropHint->hide(); }
    void dropEvent(QDropEvent *e) override {
        dropHint->hide();
        e->setDropAction(Qt::CopyAction); // never let a file manager think the file was moved
        e->accept();
        if (!take(e->mimeData())) say(T("Здесь нет ни файла, ни ссылки", "There is no file or link in this", "Тут немає ні файлу, ні посилання"));
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->matches(QKeySequence::Paste)) take(QApplication::clipboard()->mimeData());
        else QMainWindow::keyPressEvent(e);
    }
    // Pasting a file or a picture into the link field sends it; text is pasted as usual.
    bool eventFilter(QObject *o, QEvent *e) override {
        if (o == input && e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->matches(QKeySequence::Paste)) {
            const auto *m = QApplication::clipboard()->mimeData();
            const bool file = m->hasUrls() && m->urls().value(0).isLocalFile();
            if (file || (m->hasImage() && !m->hasText())) return take(m);
        }
        if (o == input && (e->type() == QEvent::FocusIn || e->type() == QEvent::FocusOut)) { // the frame around it shows the focus
            composer->setProperty("active", e->type() == QEvent::FocusIn);
            composer->style()->polish(composer);
        }
        if (!list) return false; // still building
        if (o == list && e->type() == QEvent::Resize) fitCards();
        if (o == list->viewport() && e->type() == QEvent::MouseButtonPress) pressedAt = static_cast<QMouseEvent *>(e)->pos();
        if (o == list->viewport() && e->type() == QEvent::Leave) stopPreview();
        return QMainWindow::eventFilter(o, e);
    }
    void closeEvent(QCloseEvent *e) override {
        if (tray && tray->isVisible()) { // keep receiving in the background
            hide();
            e->ignore();
            if (!settings.value("trayHint").toBool()) {
                tray->showMessage("GIF Party", T("Программа осталась в трее и показывает то, что присылают друзья.", "The program is still in the tray and shows what your friends send.", "Програма залишилася в треї й показує те, що надсилають друзі."));
                settings.setValue("trayHint", true);
            }
        } else {
            e->accept();
            qApp->quit();
        }
    }

private:
    struct Item {
        Play play;
        Card card;
        qint64 at = -1; // -1: the server has not said "start" yet
        QPointer<Overlay> overlay;
        struct { qint64 when = -1, ms = 0; bool paused = false; } moment{}; // the sender's last pause or jump; -1: none
    };

    // ---- layout ----

    // Also run after a change of language: every text is set while building.
    void buildUi() {
        if (list) stopPreview();
        const Theme t = theme(themeName()); // before the widgets: links keep the colour they were made with
        qApp->setStyleSheet(::styleSheet(t));
        QPalette p = qApp->palette();
        p.setColor(QPalette::PlaceholderText, QColor(t.dim));
        p.setColor(QPalette::Link, QColor(t.accent));
        qApp->setPalette(p);
        auto *root = new QWidget;
        root->setObjectName("page");
        auto *middle = new QHBoxLayout(root);
        middle->setContentsMargins(0, 0, 0, 0);
        middle->setSpacing(0);
        middle->addWidget(buildSidebar());
        auto *right = new QVBoxLayout;
        right->setContentsMargins(20, 16, 20, 10);
        right->setSpacing(10);
        pages = new QStackedWidget;
        pages->addWidget(buildCards());
        pages->addWidget(scrolled(buildSettings()));
        pages->addWidget(scrolled(buildChannel()));
        right->addWidget(buildComposer());
        right->addSpacing(4);
        right->addWidget(pages, 1);
        right->addWidget(buildPlayer());
        right->addLayout(buildNews());
        middle->addLayout(right, 1);
        setCentralWidget(root);
        dropHint = new QLabel(T("Отпусти, и это появится у всех", "Let go, and everyone will see it", "Відпусти, і це з’явиться в усіх"), root);
        dropHint->setObjectName("drop");
        dropHint->setAlignment(Qt::AlignCenter);
        dropHint->hide();

        showTheme();
        buildTray();
    }

    void changeLanguage(const QString &code) {
        settings.setValue("language", code);
        setLanguage(code);
        rebuild();
    }
    void rebuild() {
        const QString typed = input->text();
        buildUi(); // replaces the old widgets
        input->setText(typed);
        showPlace();
        showPeople();
        showShare();
        showUpdate();
        showSeries();
        open("settings");
    }

    QWidget *buildSidebar() {
        side = new QTreeWidget;
        side->setObjectName("side");
        side->setAccessibleName(T("Разделы", "Sections", "Розділи"));
        side->setColumnCount(2);
        side->setHeaderHidden(true);
        side->setRootIsDecorated(false);
        side->setIndentation(0);
        side->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        side->header()->setStretchLastSection(false);
        side->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        side->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        side->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(side, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *it) {
            if (it && !filling) open(it->data(0, Qt::UserRole).toString());
        });
        connect(side, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it) {
            const QString key = it->data(0, Qt::UserRole).toString();
            if (key == "newfolder") addFolder();
            else if (!key.isEmpty() && key != view) open(key);
        });
        connect(side, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &p) {
            const auto *it = side->itemAt(p);
            const QString key = it ? it->data(0, Qt::UserRole).toString() : QString();
            if (!key.startsWith("folder:")) return;
            QMenu menu(this);
            menu.addAction(T("Удалить папку", "Delete folder", "Видалити папку"), this, [this, name = key.mid(7)] {
                if (QMessageBox::question(this, T("Удалить папку", "Delete folder", "Видалити папку"), T("Удалить папку «", "Delete the folder “", "Видалити папку «") + name + T("»? Карточки из избранного и недавних останутся.", "”? Cards in Favourites and Recent will stay.", "»? Картки з обраного та недавніх залишаться."))
                    != QMessageBox::Yes) return;
                library.removeFolder(name);
                saveLibrary();
                open("recent");
            });
            menu.exec(side->mapToGlobal(p));
        });

        auto *w = new QWidget;
        w->setObjectName("sidebar");
        w->setAttribute(Qt::WA_StyledBackground);
        w->setFixedWidth(232);
        auto *col = new QVBoxLayout(w);
        col->setContentsMargins(12, 16, 12, 14);
        col->setSpacing(10);
        auto *name = new QHBoxLayout;
        auto *logo = new QLabel;
        logo->setPixmap(windowIcon().pixmap(30, 30));
        auto *words = new QLabel("GIF Party");
        words->setObjectName("brand");
        name->setContentsMargins(6, 0, 0, 0);
        name->setSpacing(10);
        name->addWidget(logo);
        name->addWidget(words, 1);
        col->addLayout(name);
        col->addWidget(side, 1);
        col->addWidget(buildPlace());
        return w;
    }

    // Where on the friends' screens the next GIF lands, and how big it is.
    QWidget *buildPlace() {
        auto *w = new QWidget;
        auto *col = new QVBoxLayout(w);
        col->setContentsMargins(0, 0, 0, 0);
        col->setSpacing(8);
        friendBox = new QComboBox;
        friendBox->setAccessibleName(T("Кому показать", "Who sees it", "Кому показати"));
        friendBox->setToolTip(friendBox->accessibleName());
        friendBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        connect(friendBox, &QComboBox::currentIndexChanged, this, [this] {
            target = friendBox->currentData().toInt();
            targetName = target ? friendBox->currentText() : QString();
            showFriend();
        });
        col->addWidget(friendBox);
        screenPicker = new ScreenPicker;
        screenPicker->onPick = [this](QPointF at) {
            settings.setValue("placeX", at.x());
            settings.setValue("placeY", at.y());
            settings.setValue("random", false);
            showPlace();
            int last = 0; // and what I have on the screens right now goes there too
            for (auto it = items.cbegin(); it != items.cend(); ++it) if (it->play.mine) last = std::max(last, it.key());
            if (last) moveGif(last, at);
        };
        col->addWidget(screenPicker);
        friendHint = hint({});
        friendHint->setAlignment(Qt::AlignCenter);
        friendHint->hide();
        col->addWidget(friendHint);
        auto *row = new QHBoxLayout;
        row->setSpacing(6);
        sizes = new QButtonGroup(w);
        const char *letters[] = {"S", "M", "L"};
        const QString spoken[] = {T("Маленький", "Small", "Малий"), T("Средний", "Medium", "Середній"), T("Большой", "Large", "Великий")};
        for (int i = 0; i < 3; ++i) {
            auto *b = chip(sizes, i, letters[i]);
            b->setAccessibleName(spoken[i]);
            b->setToolTip(spoken[i]);
            row->addWidget(b, 1);
        }
        sizes->button(std::clamp(settings.value("size", 1).toInt(), 0, 2))->setChecked(true);
        connect(sizes, &QButtonGroup::idClicked, this, [this](int id) {
            settings.setValue("size", id);
            showPlace();
        });
        randomSpot = new QPushButton;
        randomSpot->setObjectName("chip");
        randomSpot->setCheckable(true);
        randomSpot->setAccessibleName(T("Каждый раз в случайном месте", "A random spot every time", "Щоразу у випадковому місці"));
        randomSpot->setToolTip(randomSpot->accessibleName());
        connect(randomSpot, &QPushButton::clicked, this, [this](bool on) {
            settings.setValue("random", on);
            showPlace();
        });
        row->addWidget(randomSpot, 1);
        col->addLayout(row);
        effectBox = new QComboBox;
        effectBox->setAccessibleName(T("Эффект", "Effect", "Ефект"));
        effectBox->setToolTip(T("Как GIF появится у друзей", "How the GIF appears on your friends’ screens", "Як GIF з’явиться в друзів"));
        for (const QString &name : {T("Без эффекта", "No effect", "Без ефекту"), T("Влетает сбоку", "Flies in", "Влітає збоку"), T("Падает сверху", "Drops in", "Падає згори"),
                                    T("Выпрыгивает", "Pops up", "Вистрибує"), T("Раскручивается", "Spins in", "Розкручується"), T("Проявляется", "Fades in", "Проявляється"),
                                    T("Трясётся", "Shakes", "Трясеться"), T("Летает, как логотип DVD", "Bounces like the DVD logo", "Літає, як логотип DVD"), T("Прыгает", "Hops", "Стрибає"),
                                    T("Качается", "Swings", "Гойдається"), T("Пульсирует", "Pulses", "Пульсує")}) effectBox->addItem(name); // in the order of Effect::Id
        effectBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        effectBox->setCurrentIndex(std::clamp(settings.value("effect").toInt(), 0, Effect::Count - 1));
        connect(effectBox, &QComboBox::activated, this, [this](int id) { // also when the same one is chosen again
            settings.setValue("effect", id);
            screenPicker->play(id);
        });
        col->addWidget(effectBox);
        return w;
    }
    // Everyone in the channel, and the one who was chosen.
    void fillFriends() {
        if (!people && joined()) return; // the connection comes back, keep the choice
        const QSignalBlocker quiet(friendBox);
        friendBox->clear();
        friendBox->addItem(T("Экраны всех друзей", "All friends’ screens", "Екрани всіх друзів"), 0);
        int n = 0;
        for (const Person &p : client.others) {
            ++n;
            friendBox->addItem(T("Экран: ", "Screen: ", "Екран: ") + (p.name.isEmpty() ? QString(T("Друг %1", "Friend %1", "Друг %1")).arg(n) : p.name), p.id);
        }
        int row = friendBox->findData(target);
        if (row < 0 && !targetName.isEmpty()) row = friendBox->findText(targetName); // came back with a new number
        if (row < 0) say(T("Друг вышел. Выбери, кому показывать", "That friend has left. Choose who sees it", "Друг вийшов. Обери, кому показувати"));
        friendBox->setCurrentIndex(std::max(0, row));
        target = friendBox->currentData().toInt();
        targetName = target ? friendBox->currentText() : QString();
        showFriend();
    }
    void showFriend() {
        Person seen; // the chosen one, or the only one there is
        for (const Person &p : client.others) if (p.id == target || client.others.size() == 1) seen = p;
        const int watch = seen.share && isVisible() && !isMinimized() ? seen.id : 0;
        if (watch != watched) screenPicker->picture = {};
        watched = watch;
        if (people) client.watch(watch);
        screenPicker->showScreen(seen.screen);
        friendHint->setVisible(seen.id && !seen.share);
        friendHint->setText(T("Друг не включил показ экрана", "Your friend has not turned on screen view", "Друг не ввімкнув показ екрана"));
    }

    // ---- my screen on the friends' little one ----

    void shareScreen(bool on) {
        if (on == client.me.share) return;
        client.me.share = on;
        // Allowed for this channel only. Where the system asks every time, it is not remembered.
        if (on && !ScreenSource::asksFirst()) settings.setValue("share", settings.value("channel"));
        else settings.remove("share");
        on ? source.open(screen()) : source.close();
        if (people) client.introduce();
        showShare();
    }
    void showShare() {
        const bool on = client.me.share;
        const QSignalBlocker quiet(shareBox);
        shareBox->setChecked(on);
        shareButton->setVisible(on);
        shareButton->setText(watchers ? QString(T("● Твой экран видят: %1", "● Watching your screen: %1", "● Твій екран бачать: %1")).arg(watchers)
                                      : T("Показ экрана включён", "Screen view is on", "Показ екрана ввімкнено"));
        if (tray) tray->setToolTip(on ? "GIF Party: " + shareButton->text() : QString("GIF Party"));
    }
    void showUpdate() {
        updateButton->setVisible(!updater.version.isEmpty());
        updateButton->setEnabled(updater.percent < 0);
        updateButton->setText(updater.percent < 0 ? T("Обновить до ", "Update to ", "Оновити до ") + updater.version
                                                  : QString(T("Скачиваю %1%", "Downloading %1%", "Завантажую %1%")).arg(updater.percent));
    }
    QPointF place() const {
        const auto share = [](const QVariant &v) { return std::clamp(v.toDouble(), 0.0, 1.0); };
        return {share(settings.value("placeX", 0.5)), share(settings.value("placeY", 0.5))};
    }
    void showPlace() {
        const Theme t = theme(themeName());
        const bool random = settings.value("random", true).toBool();
        screenPicker->show(place(), random, sizes->checkedId(), t);
        randomSpot->setChecked(random);
        randomSpot->setIcon(drawIcon("random", random ? t.bg : t.text, 16));
    }

    void fillSidebar() {
        filling = true;
        side->clear();
        const Theme t = theme(themeName());
        const auto header = [&](const QString &text) {
            auto *it = new QTreeWidgetItem(side, {text});
            it->setFlags(Qt::NoItemFlags);
            it->setForeground(0, QColor(t.dim));
        };
        const auto entry = [&](const QString &key, const QString &icon, const QString &text, int count = -1) {
            auto *it = new QTreeWidgetItem(side, {text, count < 0 ? QString() : QString::number(count)});
            it->setData(0, Qt::UserRole, key);
            it->setIcon(0, drawIcon(icon, key == view ? t.accent : t.dim, 18));
            it->setForeground(1, QColor(t.dim));
            it->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            if (key == view) side->setCurrentItem(it);
        };
        entry("search", "search", T("Найти GIF", "Find GIFs", "Знайти GIF"));
        entry("recent", "recent", T("Недавние", "Recent", "Недавні"), int(library.view("recent").size()));
        entry("fav", "fav", T("Избранное", "Favourites", "Обране"), int(library.view("fav").size()));
        entry("sounds", "sounds", T("Звуки", "Sounds", "Звуки"), int(library.view("sounds").size()));
        entry("here", "here", T("Играло в канале", "In the channel", "Грало в каналі"), int(played.size()));
        entry("channel", "channel", T("Друзья", "Friends", "Друзі"));
        entry("settings", "settings", T("Настройки", "Settings", "Налаштування"));
        header(T("Папки", "Folders", "Папки"));
        for (const QString &f : library.folders) entry("folder:" + f, "folder", f, int(library.view("folder:" + f).size()));
        auto *add = new QTreeWidgetItem(side, {T("Новая папка", "New folder", "Нова папка")});
        add->setData(0, Qt::UserRole, "newfolder");
        add->setIcon(0, drawIcon("plus", t.dim, 18));
        add->setForeground(0, QColor(t.dim));
        filling = false;
    }

    static QPushButton *tool(const QString &text) {
        auto *b = new QPushButton(text);
        b->setObjectName("tool");
        return b;
    }
    // What is going on, under the page.
    QLayout *buildNews() {
        auto *news = new QHBoxLayout;
        status = new QLabel;
        status->setObjectName("status");
        status->setTextFormat(Qt::PlainText); // it shows names and errors that come from others
        status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto *clear = tool(T("Убрать с экрана  Esc", "Clear the screen  Esc", "Прибрати з екрана  Esc"));
        connect(clear, &QPushButton::clicked, this, [this] { clearScreen(); });
        shareButton = tool({});
        connect(shareButton, &QPushButton::clicked, this, [this] { open("channel"); });
        updateButton = new QPushButton;
        updateButton->setObjectName("primary");
        connect(updateButton, &QPushButton::clicked, this, [this] { updater.install(); });
        shareButton->hide();
        updateButton->hide();
        news->addWidget(status, 1);
        news->addWidget(shareButton);
        news->addWidget(updateButton);
        news->addWidget(clear);
        return news;
    }

    // The field, with everything a send needs under it.
    QWidget *buildComposer() {
        composer = new QFrame;
        composer->setObjectName("composer");
        auto *box = new QVBoxLayout(composer);
        box->setContentsMargins(12, 8, 8, 8);
        box->setSpacing(4);
        auto *line = new QHBoxLayout;
        line->setSpacing(4);
        auto *sign = new QLabel("›");
        sign->setObjectName("sign");
        input = new QLineEdit;
        input->setObjectName("prompt");
        input->setPlaceholderText(T("Вставь ссылку или напиши, что найти", "Paste a link or type what to find", "Встав посилання або напиши, що знайти"));
        input->setAccessibleName(T("Ссылка или поиск", "Link or search", "Посилання або пошук"));
        input->setClearButtonEnabled(true);
        input->setAcceptDrops(false); // the window takes them
        input->installEventFilter(this);
        line->addWidget(sign);
        line->addWidget(input, 1);
        box->addLayout(line);

        playButton = new QToolButton;
        playButton->setObjectName("play");
        playButton->setPopupMode(QToolButton::MenuButtonPopup);
        auto *menu = new QMenu(playButton);
        menu->addAction(T("Только звук\tCtrl+Enter", "Sound only\tCtrl+Enter", "Лише звук\tCtrl+Enter"), this, [this] { submit(true); });
        playButton->setMenu(menu);
        fileButton = tool(T("Файл", "File", "Файл"));
        fileButton->setToolTip(T("Свой GIF, видео или звук до 10 МБ. Можно и перетащить в окно.", "Your own GIF, video or sound up to 10 MB. You can also drop it on the window.", "Свій GIF, відео або звук до 10 МБ. Можна й перетягнути у вікно."));
        channelButton = tool({});
        volumeIcon = new QLabel;
        volume = new QSlider(Qt::Horizontal);
        volume->setAccessibleName(T("Громкость", "Volume", "Гучність"));
        volume->setFixedWidth(100);
        volume->setRange(0, 100);
        volume->setValue(settings.value("volume", 50).toInt());
        const auto percent = [this](int v) { volume->setToolTip(QString("%1: %2%").arg(volume->accessibleName()).arg(v)); };
        percent(volume->value());
        connect(volume, &QSlider::valueChanged, this, [this, percent](int v) {
            settings.setValue("volume", v);
            percent(v);
            updateVolume();
        });
        auto *row = new QHBoxLayout;
        row->setSpacing(6);
        row->addWidget(fileButton);
        row->addSpacing(6);
        row->addWidget(volumeIcon);
        row->addWidget(volume);
        row->addStretch();
        seriesButton = tool({});
        seriesButton->setToolTip(T("Показать друзьям одну за другой", "Show them to your friends one after another", "Показати друзям одну за одною"));
        connect(seriesButton, &QPushButton::clicked, this, [this] { seriesAt < 0 ? startSeries() : endSeries(true); });
        seriesClear = tool("✕");
        seriesClear->setToolTip(T("Очистить серию", "Empty the series", "Очистити серію"));
        seriesClear->setAccessibleName(seriesClear->toolTip());
        connect(seriesClear, &QPushButton::clicked, this, [this] {
            series.clear();
            showSeries();
        });
        seriesButton->hide();
        seriesClear->hide();
        row->addWidget(seriesButton);
        row->addWidget(seriesClear);
        row->addWidget(channelButton);
        row->addWidget(playButton);
        box->addLayout(row);

        connect(fileButton, &QPushButton::clicked, this, [this] { pickFile(); });
        const auto name = [this] { // the button says what it will do
            const bool find = !input->text().trimmed().isEmpty() && !isLink(input->text());
            playButton->setText(find ? T("Найти", "Search", "Знайти") : "▶ Play");
        };
        connect(input, &QLineEdit::textChanged, this, name);
        name();

        connect(playButton, &QToolButton::clicked, this, [this] { submit(false); });
        connect(input, &QLineEdit::returnPressed, this, [this] { submit(false); });
        auto *sound = new QShortcut(QKeySequence("Ctrl+Return"), input);
        sound->setContext(Qt::WidgetShortcut);
        connect(sound, &QShortcut::activated, this, [this] { submit(true); });
        connect(channelButton, &QPushButton::clicked, this, [this] { open("channel"); });
        connect(input, &QLineEdit::textEdited, this, [this] { typing.start(); });
        return composer;
    }

    QWidget *buildCards() {
        auto *w = new QWidget;
        auto *col = new QVBoxLayout(w);
        col->setContentsMargins(0, 0, 0, 0);
        col->setSpacing(12);
        auto *row = new QHBoxLayout;
        kinds = new QButtonGroup(w);
        const QString names[] = {T("Все", "All", "Усі"), "GIF", T("Видео", "Video", "Відео"), T("Звук", "Sound", "Звук")};
        for (int i = 0; i < 4; ++i) row->addWidget(chip(kinds, i, names[i]));
        wanted = new QButtonGroup(w); // what to search for
        const QString things[] = {"GIF", T("Прозрачные", "Transparent", "Прозорі"), T("Видео", "Video", "Відео"), T("Звуки", "Sounds", "Звуки")};
        for (int i = 0; i < 4; ++i) row->addWidget(chip(wanted, i, things[i]));
        ideas = new QWidget;
        auto *words = new QHBoxLayout(ideas);
        words->setContentsMargins(0, 0, 0, 0);
        for (const QString &word : T("кот смех танец фейл шок спасибо", "cat laugh dance fail shocked thanks", "кіт сміх танець фейл шок дякую").split(' ')) {
            auto *b = new QPushButton(word);
            b->setObjectName("chip");
            connect(b, &QPushButton::clicked, this, [this, word] {
                input->setText(word);
                search();
            });
            words->addWidget(b);
        }
        ideas->hide();
        row->addStretch();
        kinds->button(0)->setChecked(true);
        connect(kinds, &QButtonGroup::idClicked, this, [this] { fillCards(); });
        wanted->button(0)->setChecked(true);
        connect(wanted, &QButtonGroup::idClicked, this, [this] { search(); });
        col->addLayout(row);

        heading = new QLabel;
        heading->setObjectName("heading");
        heading->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // long words do not widen the window
        auto *top = new QHBoxLayout;
        top->addWidget(heading, 1);
        top->addWidget(ideas);
        col->addLayout(top);
        empty = new QLabel;
        empty->setObjectName("hint");
        empty->setWordWrap(true);
        empty->setTextInteractionFlags(Qt::TextBrowserInteraction);
        empty->setOpenExternalLinks(true);
        col->addWidget(empty);

        list = new QListWidget;
        list->setObjectName("cards");
        list->setAccessibleName(T("Карточки", "Cards", "Картки"));
        list->setViewMode(QListView::IconMode);
        list->setResizeMode(QListView::Adjust);
        list->setMovement(QListView::Static);
        list->setUniformItemSizes(true);
        list->setItemDelegate(cardPainter = new CardPainter(list));
        list->setMouseTracking(true);
        list->installEventFilter(this);
        list->viewport()->installEventFilter(this);
        connect(list, &QListWidget::itemEntered, this, [this](QListWidgetItem *it) {
            stopPreview();
            cardPainter->moving = list->indexFromItem(it);
            hovering.start();
        });
        connect(list, &QListWidget::viewportEntered, this, [this] { stopPreview(); });
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        list->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
            if (CardPainter::plus(list->visualItemRect(it)).contains(pressedAt))
                return QTimer::singleShot(0, this, [this, c = shown[it->data(Qt::UserRole).toInt()]] { toggleInSeries(c); });
            if (!CardPainter::star(list->visualItemRect(it)).contains(pressedAt)) return playRow(it);
            // later: this rebuilds the list that is reporting the click
            QTimer::singleShot(0, this, [this, c = shown[it->data(Qt::UserRole).toInt()]] {
                const Card *mine = library.find(c.url);
                change(c, [on = !(mine && mine->fav)](Card &k) { k.fav = on; });
            });
        });
        auto *enter = new QShortcut(QKeySequence("Return"), list);
        enter->setContext(Qt::WidgetShortcut);
        connect(enter, &QShortcut::activated, this, [this] { if (list->currentItem()) playRow(list->currentItem()); });
        connect(list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &p) {
            if (auto *it = list->itemAt(p)) cardMenu(shown[it->data(Qt::UserRole).toInt()], list->mapToGlobal(p));
        });
        col->addWidget(list, 1);
        return w;
    }

    // As many cards in a row as fit, stretched to the full width. The scroll bar always has its place, so cards never jump.
    void fitCards() {
        const int width = list->width() - list->verticalScrollBar()->sizeHint().width() - 4;
        const int each = width / std::max(1, width / 185);
        cardPainter->cell = {each, each * 7 / 10};
        list->setGridSize(cardPainter->cell);
    }

    // ---- the card under the mouse moves ----

    // A small animated version of a found card, or nothing.
    static QUrl previewUrl(const QString &url) {
        static const QRegularExpression tenor(R"(^(https://media\d*\.tenor\.com/[\w-]{11}AAAA)([di])(/[^/]+\.gif)$)");
        static const QRegularExpression giphy(R"(^(https://media\d*\.giphy\.com/.+/)(?:giphy(?:-downsized)?\.gif|(?:giphy\d+p|source)\.mp4))");
        if (const auto m = tenor.match(url); m.hasMatch()) return QUrl(m.captured(1) + (m.captured(2) == "i" ? "j" : "M") + m.captured(3));
        if (const auto m = giphy.match(url); m.hasMatch()) return QUrl(m.captured(1) + "200w.gif");
        return url.startsWith("file:") && url.endsWith(".gif", Qt::CaseInsensitive) ? QUrl(url) : QUrl();
    }
    void startPreview() {
        if (!cardPainter->moving.isValid()) return;
        const QUrl url = previewUrl(shown[cardPainter->moving.data(CardPainter::Row).toInt()].url);
        if (url.isEmpty()) return;
        if (url.isLocalFile()) {
            QFile f(url.toLocalFile());
            if (f.size() <= MaxFileBytes && f.open(QIODevice::ReadOnly)) runPreview(f.readAll());
            return;
        }
        if (const auto *ready = previews.object(url)) return runPreview(*ready);
        previewLoad = web.get(QNetworkRequest(url));
        connect(previewLoad, &QNetworkReply::downloadProgress, this, [r = previewLoad](qint64 got) { if (got > MaxFileBytes) r->abort(); });
        connect(previewLoad, &QNetworkReply::finished, this, [this, url, r = previewLoad] {
            r->deleteLater();
            if (r != previewLoad || r->error()) return; // the mouse has left
            const QByteArray bytes = r->readAll();
            previews.insert(url, new QByteArray(bytes), int(bytes.size() / 1024 + 1));
            runPreview(bytes);
        });
    }
    void runPreview(const QByteArray &bytes) {
        auto *source = new QBuffer;
        source->setData(bytes);
        source->open(QIODevice::ReadOnly);
        movie = std::make_unique<QMovie>(source, "gif");
        source->setParent(movie.get());
        connect(movie.get(), &QMovie::frameChanged, this, [this] {
            cardPainter->frame = movie->currentImage();
            list->update(cardPainter->moving);
        });
        movie->start();
    }
    void stopPreview() {
        hovering.stop();
        if (auto *r = std::exchange(previewLoad, nullptr).data()) r->abort();
        movie.reset();
        cardPainter->frame = {};
        if (cardPainter->moving.isValid()) list->update(cardPainter->moving);
        cardPainter->moving = QModelIndex();
    }

    QWidget *buildSettings() {
        auto *w = new QWidget;
        w->setMaximumWidth(680);
        auto *form = new QFormLayout(w);
        form->setContentsMargins(0, 6, 0, 0);
        form->setVerticalSpacing(14);
        form->setHorizontalSpacing(20);
        form->addRow(title(T("Настройки", "Settings", "Налаштування")));
        languageBox = new QComboBox;
        for (auto [name, code] : {std::pair{"Русский", "ru"}, {"English", "en"}, {"Українська", "uk"}}) languageBox->addItem(name, code);
        languageBox->setCurrentIndex(int(lang));
        connect(languageBox, &QComboBox::currentIndexChanged, this, [this] {
            // later: the change deletes the box that is reporting it
            QTimer::singleShot(0, this, [this, code = languageBox->currentData().toString()] { changeLanguage(code); });
        });
        form->addRow("Язык / Language / Мова", languageBox);
        themeBox = new QComboBox;
        themeBox->addItem(T("Чёрная", "Black", "Чорна"), "midnight");
        themeBox->addItem(T("Светлая", "Light", "Світла"), "daylight");
        themeBox->setCurrentIndex(std::max(0, themeBox->findData(themeName())));
        connect(themeBox, &QComboBox::currentIndexChanged, this, [this] {
            settings.setValue("theme", themeBox->currentData());
            QTimer::singleShot(0, this, [this] { rebuild(); });
        });
        form->addRow(T("Тема", "Theme", "Тема"), themeBox);

        auto *seconds = new QSpinBox;
        seconds->setRange(0, 600);
        seconds->setSpecialValueText(T("пока не уберут", "until it is taken away", "доки не приберуть"));
        seconds->setSuffix(T(" с", " s", " с"));
        seconds->setValue(settings.value("gifSeconds", 0).toInt());
        connect(seconds, &QSpinBox::valueChanged, this, [this](int v) { settings.setValue("gifSeconds", v); });
        form->addRow(T("Сколько висит GIF", "How long a GIF stays", "Скільки висить GIF"), seconds);

        keyEdit = new QLineEdit(settings.value("giphyKey").toString());
        keyEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
        keyEdit->setPlaceholderText(T("необязательно: ключ Giphy", "optional: Giphy key", "необов’язково: ключ Giphy"));
        connect(keyEdit, &QLineEdit::editingFinished, this, [this] { settings.setValue("giphyKey", apiKey()); });
        form->addRow(T("Поиск GIF", "GIF search", "Пошук GIF"), keyEdit);
        auto *get = hint(T("Поиск уже работает через Tenor, а если он не ответит, через сайт Giphy. Чтобы всегда искать в Giphy, нужен бесплатный ключ: <a href='https://developers.giphy.com/dashboard/'>developers.giphy.com</a> → Create an App → API.", "Search already works through Tenor, and through the Giphy site if Tenor does not answer. To always search Giphy, get a free key: <a href='https://developers.giphy.com/dashboard/'>developers.giphy.com</a> → Create an App → API.", "Пошук уже працює через Tenor, а якщо він не відповість, через сайт Giphy. Щоб завжди шукати в Giphy, потрібен безкоштовний ключ: <a href='https://developers.giphy.com/dashboard/'>developers.giphy.com</a> → Create an App → API."));
        get->setOpenExternalLinks(true);
        get->setMinimumWidth(420); // or the form keeps room for more lines than there are
        form->addRow("", get);
        form->addRow("YouTube, TikTok…", hint(Fetcher::ytDlpPath().isEmpty()
            ? T("Установи yt-dlp: такие ссылки скачивает она. Она нужна каждому, кто хочет их видеть.", "Install yt-dlp: it downloads such links. Everyone who wants to see them needs it.", "Встанови yt-dlp: такі посилання завантажує вона. Вона потрібна кожному, хто хоче їх бачити.")
            : T("Работает: yt-dlp найдена.", "Works: yt-dlp found.", "Працює: yt-dlp знайдено.")));
        auto *look = new QPushButton(T("Проверить обновления", "Check for updates", "Перевірити оновлення"));
        connect(look, &QPushButton::clicked, this, [this] { updater.check(true); });
        form->addRow(T("Версия ", "Version ", "Версія ") + QCoreApplication::applicationVersion(), look);
        form->addRow(T("Горячие клавиши", "Hotkeys", "Гарячі клавіші"), hint(Hotkeys::Supported
            ? T("Правый клик по карточке → «Назначить клавишу». Ctrl+Shift+Backspace убирает всё с экрана.", "Right-click a card → “Set a key”. Ctrl+Shift+Backspace clears the screen.", "Правий клік по картці → «Призначити клавішу». Ctrl+Shift+Backspace прибирає все з екрана.")
            : T("На Linux клавиши назначает сама система. Правый клик по карточке → «Скопировать команду для клавиши». Команда gifparty --clear убирает всё с экрана.", "On Linux the system sets the keys. Right-click a card → “Copy the command for a key”. The command gifparty --clear clears the screen.", "На Linux клавіші призначає сама система. Правий клік по картці → «Скопіювати команду для клавіші». Команда gifparty --clear прибирає все з екрана.")));
        form->addRow(T("Повторить последнюю", "Send the last one again", "Повторити останню"), keyButton("again"));
        form->addRow(T("Убрать мою последнюю", "Remove my last one", "Прибрати мою останню"), keyButton("remove-last"));
        randomFrom = new QComboBox;
        randomFrom->setAccessibleName(T("Откуда брать случайную", "Where the random one comes from", "Звідки брати випадкову"));
        connect(randomFrom, &QComboBox::activated, this, [this] { settings.setValue("randomFrom", randomFrom->currentData()); });
        form->addRow(T("Случайная из папки", "A random one from a folder", "Випадкова з папки"), pair(randomFrom, keyButton("random")));
        return w;
    }

    QWidget *buildChannel() {
        auto *w = new QWidget;
        w->setMaximumWidth(620);
        auto *col = new QVBoxLayout(w);
        col->setContentsMargins(0, 6, 0, 0);
        col->setSpacing(14);
        const auto big = [](const QString &text) {
            auto *b = new QPushButton(text);
            b->setObjectName("primary");
            return b;
        };
        const auto subtitle = [](const QString &text) {
            auto *l = new QLabel(text);
            l->setObjectName("subtitle");
            return l;
        };

        outside = new QWidget; // not in a channel yet
        auto *out = new QVBoxLayout(outside);
        out->setContentsMargins(0, 0, 0, 0);
        out->setSpacing(14);
        out->addWidget(title(T("Позови друзей", "Invite your friends", "Поклич друзів")));
        out->addWidget(hint(T("Создай канал и отправь друзьям приглашение. Всё, что ты включишь, сразу появится у них на экране.", "Create a channel and send your friends the invite. Whatever you play appears on their screens at once.", "Створи канал і надішли друзям запрошення. Усе, що ти ввімкнеш, одразу з’явиться в них на екрані.")));
        auto *create = big(T("Создать канал", "Create a channel", "Створити канал"));
        out->addWidget(create, 0, Qt::AlignLeft);
        out->addSpacing(10);
        out->addWidget(subtitle(T("Друг уже прислал приглашение?", "Did a friend send you an invite?", "Друг уже надіслав запрошення?")));
        inviteEdit = new QLineEdit;
        inviteEdit->setPlaceholderText(T("Вставь приглашение сюда", "Paste the invite here", "Встав запрошення сюди"));
        inviteEdit->setAccessibleName(T("Приглашение", "Invite", "Запрошення"));
        auto *accept = new QPushButton(T("Войти", "Join", "Увійти"));
        out->addLayout(pair(inviteEdit, accept));
        col->addWidget(outside);

        inside = new QWidget;
        auto *in = new QVBoxLayout(inside);
        in->setContentsMargins(0, 0, 0, 0);
        in->setSpacing(14);
        peopleTitle = title({});
        in->addWidget(peopleTitle);
        in->addWidget(hint(T("Отправь приглашение друзьям. Оно работает как пароль: кто его знает, тот и в канале.", "Send the invite to your friends. It works like a password: whoever has it is in the channel.", "Надішли запрошення друзям. Воно працює як пароль: хто його знає, той і в каналі.")));
        inviteShown = new QLineEdit;
        inviteShown->setReadOnly(true);
        inviteShown->setAccessibleName(T("Приглашение", "Invite", "Запрошення"));
        copyButton = big({});
        in->addLayout(pair(inviteShown, copyButton));
        shareBox = new QCheckBox(T("Показывать друзьям мой экран", "Show my screen to friends", "Показувати друзям мій екран"));
        connect(shareBox, &QCheckBox::toggled, this, [this](bool on) { shareScreen(on); });
        in->addWidget(shareBox);
        in->addWidget(hint(T("Они увидят его уменьшенным, когда выбирают место для GIF. Его увидит каждый, у кого есть приглашение, поэтому не держи на экране личное. Выключить можно в любой момент.", "They see it scaled down while placing a GIF. Everyone who has the invite can see it, so keep private things off the screen. You can turn it off at any moment.", "Вони побачать його зменшеним, коли обирають місце для GIF. Його побачить кожен, хто має запрошення, тому не тримай на екрані особисте. Вимкнути можна будь-коли.")));
        auto *leave = new QPushButton(T("Выйти из канала", "Leave the channel", "Вийти з каналу"));
        in->addWidget(leave, 0, Qt::AlignLeft);
        col->addWidget(inside);

        col->addSpacing(10);
        auto *nameEdit = new QLineEdit(settings.value("name").toString());
        nameEdit->setMaxLength(24);
        nameEdit->setPlaceholderText(T("Твоё имя, его увидят друзья", "Your name, friends will see it", "Твоє ім’я, його побачать друзі"));
        nameEdit->setAccessibleName(T("Твоё имя", "Your name", "Твоє ім’я"));
        nameEdit->setMaximumWidth(360);
        connect(nameEdit, &QLineEdit::editingFinished, this, [this, nameEdit] {
            if (client.me.name == nameEdit->text().simplified()) return;
            client.me.name = nameEdit->text().simplified();
            settings.setValue("name", client.me.name);
            if (people) client.introduce();
        });
        col->addWidget(nameEdit);
        showOthers = new QCheckBox(T("Показывать то, что присылают другие", "Show what others send", "Показувати те, що надсилають інші"));
        hearOthers = new QCheckBox(T("Звук от других", "Sound from others", "Звук від інших"));
        for (auto [box, key] : {std::pair{showOthers, "showOthers"}, {hearOthers, "hearOthers"}}) {
            box->setChecked(settings.value(key, true).toBool());
            connect(box, &QCheckBox::toggled, this, [this, key](bool on) {
                settings.setValue(key, on);
                updateVolume();
            });
            col->addWidget(box);
        }

        more = new QPushButton(T("Свой сервер…", "Your own server…", "Свій сервер…"));
        more->setObjectName("quiet");
        more->setCheckable(true);
        col->addWidget(more, 0, Qt::AlignLeft);
        auto *own = new QWidget;
        auto *form = new QFormLayout(own);
        form->setContentsMargins(0, 0, 0, 0);
        form->setVerticalSpacing(12);
        hostBox = new QCheckBox(QString(T("Держать сервер на этом компьютере (порт %1)", "Run the server on this computer (port %1)", "Тримати сервер на цьому комп’ютері (порт %1)")).arg(Server::DefaultPort));
        form->addRow(hostBox);
        serverEdit = new QLineEdit(server || joined() ? settings.value("server").toString() : home());
        serverEdit->setPlaceholderText("wss://example.com:8443");
        form->addRow(T("Адрес", "Address", "Адреса"), serverEdit);
        channelEdit = new QLineEdit(settings.value("channel").toString());
        channelEdit->setPlaceholderText(T("код канала", "channel code", "код каналу"));
        auto *enter = new QPushButton(T("Подключиться", "Connect", "Під’єднатися"));
        form->addRow(T("Код", "Code", "Код"), pair(channelEdit, enter));
        col->addWidget(own);
        col->addStretch();
        own->hide();
        connect(more, &QPushButton::toggled, own, &QWidget::setVisible);
        more->setChecked(server || home().isEmpty());

        hostBox->setChecked(server != nullptr);
        connect(hostBox, &QCheckBox::toggled, this, [this](bool on) { host(on); });
        connect(create, &QPushButton::clicked, this, [this] { createChannel(); });
        connect(enter, &QPushButton::clicked, this, [this] { join(); });
        connect(channelEdit, &QLineEdit::returnPressed, this, [this] { join(); });
        const auto byInvite = [this] {
            if (!acceptInvite(inviteEdit->text())) say(T("Это не похоже на приглашение: оно начинается с ws:// или wss:// и содержит код после #", "This is not an invite: it starts with ws:// or wss:// and has a code after #", "Це не схоже на запрошення: воно починається з ws:// або wss:// і містить код після #"));
        };
        connect(accept, &QPushButton::clicked, this, byInvite);
        connect(inviteEdit, &QLineEdit::returnPressed, this, byInvite);
        connect(copyButton, &QPushButton::clicked, this, [this] { copyInvite(); });
        connect(leave, &QPushButton::clicked, this, [this] { leaveChannel(); });
        return w;
    }

    void buildTray() {
        delete std::exchange(tray, nullptr);
        if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
        tray = new QSystemTrayIcon(windowIcon(), this);
        auto *menu = new QMenu(this);
        menu->addAction(T("Открыть", "Open", "Відкрити"), this, [this] { bringUp(); });
        menu->addAction(T("Убрать всё с экрана", "Clear the screen", "Прибрати все з екрана"), this, [this] { clearScreen(); });
        menu->addSeparator();
        menu->addAction(T("Выход", "Quit", "Вихід"), qApp, [] { qApp->quit(); });
        tray->setContextMenu(menu);
        tray->setToolTip("GIF Party");
        connect(tray, &QSystemTrayIcon::activated, this, [this](auto why) {
            if (why == QSystemTrayIcon::Trigger) bringUp();
        });
        tray->show();
    }

    static QPushButton *chip(QButtonGroup *group, int id, const QString &text) {
        auto *b = new QPushButton(text);
        b->setObjectName("chip");
        b->setCheckable(true);
        group->addButton(b, id);
        return b;
    }
    static QLabel *title(const QString &text) {
        auto *l = new QLabel(text);
        l->setObjectName("title");
        return l;
    }
    static QLabel *hint(const QString &text) {
        auto *l = new QLabel(text);
        l->setObjectName("hint");
        l->setWordWrap(true);
        return l;
    }
    // A page that does not fit a small window scrolls instead of making the window grow.
    static QWidget *scrolled(QWidget *page) {
        auto *area = new QScrollArea;
        area->setObjectName("scrolled");
        area->setFrameShape(QFrame::NoFrame);
        area->setWidgetResizable(true);
        area->setWidget(page);
        page->setAutoFillBackground(false);
        area->viewport()->setAutoFillBackground(false);
        return area;
    }
    static QLayout *pair(QWidget *a, QWidget *b) {
        auto *row = new QHBoxLayout;
        row->setSpacing(8);
        row->addWidget(a, 1);
        row->addWidget(b);
        return row;
    }

    // ---- views ----

    void open(const QString &key) {
        if (key.isEmpty() || key == "newfolder") return;
        view = key;
        fillSidebar();
        if (key == "settings") {
            randomFrom->clear(); // the folders may have changed
            randomFrom->addItem(T("Избранное", "Favourites", "Обране"), QString());
            for (const QString &f : library.folders) randomFrom->addItem(f, f);
            randomFrom->setCurrentIndex(std::max(0, randomFrom->findData(settings.value("randomFrom").toString())));
            pages->setCurrentIndex(SettingsPage);
        }
        else if (key == "channel") pages->setCurrentIndex(ChannelPage);
        else {
            pages->setCurrentIndex(CardsPage);
            fillCards();
            if (key == "search" && found.isEmpty()) search();
        }
    }

    void fillCards() {
        stopPreview();
        const bool searching = view == "search";
        QList<QWidget *> tools{ideas}, filters;
        for (auto *b : wanted->buttons()) tools << b;
        for (auto *b : kinds->buttons()) filters << b;
        if (!searching) tools.swap(filters);
        for (auto *x : filters) x->hide(); // first: both rows at once would make the window wider
        for (auto *x : tools) x->show();
        const QHash<QString, QString> names{{"recent", T("Недавно играло", "Last played", "Нещодавно грало")}, {"fav", T("Избранное", "Favourites", "Обране")}, {"sounds", T("Звуки", "Sounds", "Звуки")},
                                            {"here", T("Играло в канале", "Played in the channel", "Грало в каналі")}};
        const QString site = foundAt == Tenor ? T(" на Tenor", " on Tenor", " на Tenor") : foundAt == MyInstants ? T(" на MyInstants", " on MyInstants", " на MyInstants") : QString(", powered by GIPHY");
        heading->setText(!searching ? names.value(view, view.mid(7)) : (foundFor.isEmpty() ? T("Сейчас популярно", "Popular now", "Зараз популярно") : "«" + foundFor + "»") + site);
        const QList<Card> all = searching ? found : view == "here" ? played : library.view(view);
        const char *filter[] = {"", "gif", "video", "sound"};
        const QString kind = searching ? "" : filter[kinds->checkedId()];
        const int scroll = list->verticalScrollBar()->value();
        shown.clear();
        list->clear();
        for (const Card &c : all) {
            if (!kind.isEmpty() && c.kind != kind) continue;
            const Card *mine = library.find(c.url);
            auto *it = new QListWidgetItem(c.title.isEmpty() ? T("Без названия", "Untitled", "Без назви") : c.title, list);
            it->setData(CardPainter::Row, int(shown.size()));
            it->setData(CardPainter::Picture, picture(c));
            it->setData(CardPainter::Kind, c.kind);
            it->setData(CardPainter::Fav, mine && mine->fav);
            it->setData(CardPainter::Turn, inSeries(c) + 1);
            it->setData(CardPainter::Hotkey, mine ? mine->hotkey : QString());
            it->setData(CardPainter::NameAlways, !searching); // the names that come with a search are long and say little
            it->setToolTip(c.title.toHtmlEscaped());
            shown << c;
        }
        list->verticalScrollBar()->setValue(scroll);
        empty->setText(searching ? T("Здесь появятся GIF. Напиши наверху, что найти.", "GIFs will appear here. Type at the top what to find.", "Тут з’являться GIF. Напиши вгорі, що знайти.")
                       : view == "fav" ? T("Пока пусто. Наведи мышь на карточку и нажми звёздочку.", "Nothing here yet. Point at a card and press the star.", "Поки порожньо. Наведи мишу на картку й натисни зірочку.")
                                       : T("Пока пусто. Вставь ссылку наверху, перетащи сюда файл или открой «Найти GIF».", "Nothing here yet. Paste a link at the top, drop a file here or open “Find GIFs”.", "Поки порожньо. Встав посилання вгорі, перетягни сюди файл або відкрий «Знайти GIF»."));
        empty->setVisible(shown.isEmpty());
    }

    QImage picture(const Card &c) {
        if (const auto it = webThumbs.constFind(c.thumb); it != webThumbs.constEnd()) return *it;
        if (c.kind == "sound") return {};
        const QString file = library.thumbFile(c.url);
        if (const auto it = pictures.constFind(file); it != pictures.constEnd()) return *it;
        const QImage img(file);
        if (!img.isNull()) pictures[file] = img;
        return img;
    }

    void cardMenu(const Card &c, const QPoint &at) {
        QMenu menu(this);
        const Card *mine = library.find(c.url);
        const bool fav = mine && mine->fav;
        menu.addAction("Play", this, [=, this] { playCard(c); });
        menu.addAction(fav ? T("Убрать из избранного", "Remove from favourites", "Прибрати з обраного") : T("В избранное", "Add to favourites", "В обране"), this, [=, this] {
            change(c, [=](Card &k) { k.fav = !fav; });
        });
        menu.addAction(inSeries(c) < 0 ? T("Добавить в серию", "Add to the series", "Додати до серії") : T("Убрать из серии", "Remove from the series", "Прибрати із серії"), this, [=, this] { toggleInSeries(c); });
        auto *folders = menu.addMenu(T("В папку", "Move to folder", "У папку"));
        for (const QString &f : library.folders)
            folders->addAction(f, this, [=, this] { change(c, [=](Card &k) { k.folder = f; }); });
        folders->addAction(T("+ Новая папка", "+ New folder", "+ Нова папка"), this, [=, this] {
            const QString f = addFolder();
            if (!f.isEmpty()) change(c, [=](Card &k) { k.folder = f; });
        });
        if (mine && !mine->folder.isEmpty())
            menu.addAction(T("Убрать из папки", "Remove from folder", "Прибрати з папки"), this, [=, this] { change(c, [](Card &k) { k.folder.clear(); }); });
        menu.addAction(T("Переименовать…", "Rename…", "Перейменувати…"), this, [=, this] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, T("Название", "Name", "Назва"), T("Название карточки", "Card name", "Назва картки"), QLineEdit::Normal, c.title, &ok).trimmed();
            if (ok && !name.isEmpty()) change(c, [=](Card &k) { k.title = name.left(100); });
        });
        if (Hotkeys::Supported) {
            menu.addAction(T("Назначить клавишу…", "Set a key…", "Призначити клавішу…"), this, [=, this] { askHotkey(c); });
        } else {
            menu.addAction(T("Скопировать команду для клавиши", "Copy the command for a key", "Скопіювати команду для клавіші"), this, [=, this] {
                change(c, [](Card &) {}); // so that the command finds the card with its title and kind
                copyCommand({"--play", c.url});
            });
        }
        if (!c.url.startsWith("file:"))
            menu.addAction(T("Скопировать ссылку", "Copy link", "Скопіювати посилання"), this, [=] { QApplication::clipboard()->setText(c.url); });
        if (mine) {
            menu.addSeparator();
            menu.addAction(T("Удалить из библиотеки", "Delete from library", "Видалити з бібліотеки"), this, [=, this] {
                change(c, [](Card &k) { k.fav = false; k.folder.clear(); k.hotkey.clear(); k.played = 0; });
                registerHotkeys();
            });
        }
        menu.exec(at);
    }

    template <class F> void change(const Card &c, F edit) {
        if (view == "search" && !c.thumb.isEmpty() && webThumbs.contains(c.thumb)) library.saveThumb(c.url, webThumbs[c.thumb]);
        edit(library.keep(c));
        library.prune();
        saveLibrary();
        refresh();
    }
    void refresh() {
        fillSidebar();
        if (pages->currentIndex() == CardsPage) fillCards();
    }
    void saveLibrary() {
        if (!library.save()) say(T("Не удалось сохранить библиотеку на диск", "Could not save the library to disk", "Не вдалося зберегти бібліотеку на диск"));
    }

    QString addFolder() {
        const QString name = QInputDialog::getText(this, T("Новая папка", "New folder", "Нова папка"), T("Название папки", "Folder name", "Назва папки")).trimmed().left(40);
        if (!name.isEmpty() && !library.folders.contains(name)) {
            library.folders << name;
            saveLibrary();
        }
        fillSidebar();
        return name;
    }

    bool askKeys(QString &keys) {
        QDialog d(this);
        d.setWindowTitle(T("Горячая клавиша", "Hotkey", "Гаряча клавіша"));
        auto *col = new QVBoxLayout(&d);
        col->addWidget(hint(T("F1–F24 или сочетание с Ctrl, Alt или Win. Пустое поле убирает клавишу.", "F1–F24, or a combination with Ctrl, Alt or Win. An empty field removes the key.", "F1–F24 або поєднання з Ctrl, Alt чи Win. Порожнє поле прибирає клавішу.")));
        auto *edit = new QKeySequenceEdit(QKeySequence(keys, QKeySequence::PortableText));
        edit->setMaximumSequenceLength(1);
        edit->setClearButtonEnabled(true);
        col->addWidget(edit);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        col->addWidget(buttons);
        if (d.exec() != QDialog::Accepted) return false;
        keys = edit->keySequence().toString(QKeySequence::PortableText);
        return true;
    }
    void askHotkey(const Card &c) {
        const Card *mine = library.find(c.url);
        QString keys = mine ? mine->hotkey : QString();
        if (!askKeys(keys)) return;
        freeKeys(keys);
        change(c, [=](Card &k) { k.hotkey = keys; });
        if (!registerHotkeys().contains(keys)) return;
        change(c, [](Card &k) { k.hotkey.clear(); });
        sayTaken(keys);
    }
    // Returns the keys that could not be taken.
    QStringList registerHotkeys() {
        QStringList failed;
        if (!Hotkeys::Supported) return failed;
        hotkeys.clear();
        hotkeys.add("Ctrl+Shift+Backspace", [this] { clearScreen(); });
        const auto own = [&](const char *name, std::function<void()> action) {
            const QString keys = settings.value(QString("keys/") + name).toString();
            if (!keys.isEmpty() && !hotkeys.add(keys, std::move(action))) failed << keys;
        };
        own("again", [this] { playAgain(); });
        own("remove-last", [this] { removeLast(); });
        own("random", [this] { playRandom(settings.value("randomFrom").toString()); });
        for (const Card &c : library.cards)
            if (!c.hotkey.isEmpty() && !hotkeys.add(c.hotkey, [this, url = c.url] { playUrl(url); })) failed << c.hotkey;
        return failed;
    }

    // For the key settings of a Linux desktop: a line for niri's config, or a command for the others.
    static QString command(const QStringList &args, bool niri) {
        QStringList words;
        for (QString a : QStringList{QCoreApplication::applicationFilePath()} + args)
            words << (niri ? "\"" + a.replace("\\", "\\\\").replace("\"", "\\\"") + "\"" : "'" + a.replace("'", "'\\''") + "'");
        return niri ? "Mod+F6 { spawn " + words.join(' ') + "; }" : words.join(' ');
    }
    void copyCommand(const QStringList &args) {
        QApplication::clipboard()->setText(command(args, qgetenv("XDG_CURRENT_DESKTOP").contains("niri")));
        say(T("Команда скопирована: вставь её в настройки клавиш своей системы", "Command copied: paste it into your system’s key settings", "Команду скопійовано: встав її в налаштування клавіш своєї системи"));
    }
    // The program's own actions that can have a key; `name` is both the setting and the command.
    QWidget *keyButton(const QString &name) {
        auto *b = new QPushButton;
        const auto label = [this, b, name] {
            const QString keys = settings.value("keys/" + name).toString();
            b->setText(!Hotkeys::Supported ? T("Скопировать команду", "Copy the command", "Скопіювати команду") : keys.isEmpty() ? T("Назначить клавишу…", "Set a key…", "Призначити клавішу…") : keys);
        };
        label();
        connect(b, &QPushButton::clicked, this, [=, this] {
            if (!Hotkeys::Supported) return copyCommand(name == "random" ? QStringList{"--random", randomFrom->currentData().toString()} : QStringList{"--" + name});
            QString keys = settings.value("keys/" + name).toString();
            if (!askKeys(keys)) return;
            freeKeys(keys);
            settings.setValue("keys/" + name, keys);
            if (registerHotkeys().contains(keys)) {
                settings.remove("keys/" + name);
                sayTaken(keys);
            }
            saveLibrary();
            QTimer::singleShot(0, this, [this] { rebuild(); }); // another button may have lost this key
        });
        return b;
    }
    // One key does one thing.
    void freeKeys(const QString &keys) {
        if (keys.isEmpty()) return;
        for (Card &other : library.cards) if (other.hotkey == keys) other.hotkey.clear();
        for (const char *name : {"again", "remove-last", "random"}) if (settings.value(QString("keys/") + name) == keys) settings.remove(QString("keys/") + name);
    }
    void sayTaken(const QString &keys) {
        say(T("Клавиша ", "The key ", "Клавіша ") + keys + T(" не подходит или занята другой программой", " does not fit or is taken by another program", " не підходить або зайнята іншою програмою"));
    }

    // ---- search ----

    QString apiKey() const { return keyEdit->text().trimmed(); }
    static bool isLink(const QString &s) {
        static const QRegularExpression bare(R"(^[\w-]+(\.[\w-]+)+/\S+$)"); // tenor.com/view/…
        const QString t = s.trimmed();
        return t.contains("://") || bare.match(t).hasMatch() || (QDir::isAbsolutePath(t) && QFileInfo(t).isFile());
    }
    static QUrl toUrl(const QString &s) {
        const QString t = s.trimmed();
        if (QDir::isAbsolutePath(t)) return QUrl::fromLocalFile(t);
        QUrl url(t.contains("://") ? t : "https://" + t);
        if (url.scheme() == "http" && !urlAllowed(url)) url.setScheme("https"); // nearly every site has both
        return url;
    }

    void search() {
        const QString words = isLink(input->text()) ? QString() : input->text().trimmed(); // nothing: what is popular now
        if (view != "search") {
            view = "search"; // open() would start a search of its own
            fillSidebar();
            pages->setCurrentIndex(CardsPage);
            fillCards();
        }
        ask(words, sources(), ++searchId);
    }
    enum Thing { Gifs, Stickers, Clips, Sounds }; // the buttons over the cards
    enum Source { GiphyApi, Tenor, GiphySite, MyInstants };
    QList<Source> sources() const {
        switch (wanted->checkedId()) {
        case Clips: return {GiphySite}; // with sound, and plays without yt-dlp
        case Sounds: return {MyInstants};
        default: return apiKey().isEmpty() ? QList{Tenor, GiphySite} : QList{GiphyApi, Tenor, GiphySite};
        }
    }
    // One place after another until something is found.
    void ask(const QString &words, QList<Source> places, int mine, const QString &trouble = {}) {
        if (places.isEmpty()) {
            found.clear();
            foundFor = words;
            if (view == "search") fillCards();
            return say(trouble.isEmpty() ? T("Ничего не нашлось", "Nothing found", "Нічого не знайшлося") : trouble);
        }
        const Source from = places.takeFirst();
        const int thing = wanted->checkedId();
        const QUrl url = from == GiphyApi ? giphySearch(words) : from == Tenor ? tenorSearch(words, thing == Stickers)
                       : from == MyInstants ? soundSearch(words) : giphySite(words, thing == Stickers ? "stickers" : thing == Clips ? "clips" : "gifs");
        if (url.isEmpty()) return ask(words, places, mine, trouble);
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, "Mozilla/5.0");
        req.setTransferTimeout(8000);
        say(T("Ищу…", "Searching…", "Шукаю…"));
        auto *r = web.get(req);
        connect(r, &QNetworkReply::finished, this, [=, this] {
            r->deleteLater();
            if (mine != searchId) return; // a newer search is running
            const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QString problem = trouble;
            if (r->error() && problem.isEmpty()) // the error text would show the address with the key in it
                problem = from == GiphyApi && (code == 401 || code == 403) ? T("Giphy не принял ключ, проверь его в настройках", "Giphy rejected the key, check it in Settings", "Giphy не прийняв ключ, перевір його в налаштуваннях")
                        : T("Поиск не удался: нет связи", "Search failed: no connection", "Пошук не вдався: немає зв’язку");
            const QByteArray answer = r->error() ? QByteArray() : r->readAll();
            const QList<Card> cards = from == GiphyApi ? parseGiphy(answer) : from == Tenor ? parseTenor(answer) : from == MyInstants ? parseSounds(answer) : parseGiphySite(answer);
            if (cards.isEmpty()) return ask(words, places, mine, problem);
            found = cards;
            foundFor = words;
            foundAt = from;
            for (const Card &c : found) loadThumb(c.thumb);
            if (view == "search") fillCards();
            say(from == GiphyApi || trouble.contains("Giphy") ? trouble : QString()); // a refused key is worth knowing
        });
    }
    QUrl giphySearch(const QString &words) const {
        QUrl url(QString("https://api.giphy.com/v1/%1/%2").arg(wanted->checkedId() == Stickers ? "stickers" : "gifs", words.isEmpty() ? "trending" : "search"));
        QUrlQuery q;
        q.addQueryItem("api_key", QUrl::toPercentEncoding(apiKey()));
        if (!words.isEmpty()) q.addQueryItem("q", QUrl::toPercentEncoding(words));
        q.addQueryItem("limit", "30");
        q.addQueryItem("rating", "pg-13");
        url.setQuery(q);
        return url;
    }
    static QString slug(const QString &words) { // as both sites have it in their addresses
        static const QRegularExpression other("[^\\p{L}\\p{N}]+", QRegularExpression::UseUnicodePropertiesOption);
        return QUrl::toPercentEncoding(words.toLower().split(other, Qt::SkipEmptyParts).join('-'));
    }
    // Tenor has no API for new programs, but its public search page needs no key.
    static QUrl tenorSearch(const QString &words, bool transparent) {
        if (words.isEmpty()) return QUrl(transparent ? "https://tenor.com/search/trending-gifs?format=stickers" : "https://tenor.com/");
        const QString name = slug(words);
        return name.isEmpty() ? QUrl() : QUrl("https://tenor.com/search/" + name + "-gifs" + (transparent ? "?format=stickers" : ""));
    }
    // shortcut: reads the page's markup, so a redesign of tenor.com stops it; then use an API with a key.
    static QList<Card> parseTenor(const QByteArray &page) {
        static const QRegularExpression figure("<figure class=\"UniversalGifListItem.*?</figure>", QRegularExpression::DotMatchesEverythingOption);
        static const QRegularExpression image(R"re(<img src="https://media\d*\.tenor\.com/([\w-]{11})AAAA\w/([^"/]+)\.\w+"[^>]*?\salt="([^"]*)")re");
        QList<Card> cards;
        for (auto it = figure.globalMatch(QString::fromUtf8(page)); it.hasNext();) {
            const QString html = it.next().captured();
            const auto m = image.match(html);
            if (!m.hasMatch()) continue;
            const bool sticker = html.contains("class=\"Sticker\"");
            // The five letters after the id choose the version: d full size, i the same with transparency, N a still picture.
            const QString base = "https://media.tenor.com/" + m.captured(1), name = "/" + m.captured(2);
            cards << Card{base + (sticker ? "AAAAi" : "AAAAd") + name + ".gif", QTextDocumentFragment::fromHtml(m.captured(3)).toPlainText().left(100),
                          "gif", {}, {}, false, 0, base + "AAAAN" + name + ".png"};
        }
        return cards;
    }
    static QUrl giphySite(const QString &words, const QString &thing) { // gifs, stickers or clips
        if (words.isEmpty()) return QUrl("https://giphy.com/trending-" + thing);
        const QString name = slug(words);
        return name.isEmpty() ? QUrl() : QUrl("https://giphy.com/search/" + name + (thing == "gifs" ? QString() : "-" + thing));
    }
    static QUrl soundSearch(const QString &words) {
        return QUrl(words.isEmpty() ? QString("https://www.myinstants.com/en/index/us/") : "https://www.myinstants.com/en/search/?name=" + QUrl::toPercentEncoding(words));
    }
    // shortcut: reads the page's markup, like parseTenor.
    static QList<Card> parseSounds(const QByteArray &page) {
        static const QRegularExpression sound(R"re(play\('(/media/sounds/[^'"<>]+)'.*?class="instant-link[^"]*">([^<]*)<)re", QRegularExpression::DotMatchesEverythingOption);
        QList<Card> cards;
        for (auto it = sound.globalMatch(QString::fromUtf8(page)); it.hasNext();) {
            const auto m = it.next();
            cards << Card{"https://www.myinstants.com" + m.captured(1), QTextDocumentFragment::fromHtml(m.captured(2)).toPlainText().trimmed().left(100), "sound"};
        }
        return cards;
    }
    // shortcut: reads giphy.com's own markup, like parseTenor. The page carries the list as JSON inside a JavaScript string.
    static QList<Card> parseGiphySite(const QByteArray &page) {
        const QByteArray mark = R"(\"initialGifs\":)";
        qsizetype from = page.indexOf(mark), end = from;
        if (from < 0) return {};
        from += mark.size();
        for (end = from; end < page.size() && page[end] != '"'; ++end) if (page[end] == '\\') ++end; // to the end of the string
        const QByteArray text = QJsonDocument::fromJson("[\"" + page.mid(from, end - from) + "\"]")[0].toString().toUtf8();
        int depth = 0;
        bool quoted = false;
        for (qsizetype i = 0; i < text.size(); ++i) { // to the end of the list
            if (text[i] == '\\') ++i;
            else if (text[i] == '"') quoted = !quoted;
            else if (!quoted && (text[i] == '[' || text[i] == '{')) ++depth;
            else if (!quoted && (text[i] == ']' || text[i] == '}') && --depth == 0) return parseGiphy("{\"data\":" + text.left(i + 1) + "}");
        }
        return {};
    }
    static QList<Card> parseGiphy(const QByteArray &json) {
        QList<Card> cards;
        for (const auto &v : QJsonDocument::fromJson(json)["data"].toArray()) {
            const auto o = v.toObject(), images = o["images"].toObject();
            QString gif = images["downsized"]["url"].toString();
            if (gif.isEmpty()) gif = images["original"]["url"].toString();
            const auto films = o["video"]["assets"].toObject(); // a clip with sound
            for (const char *size : {"source", "360p", "720p", "480p"}) // the last one there is wins
                if (const QString film = films[size]["url"].toString(); !film.isEmpty()) gif = film;
            const Card c{gif, o["title"].toString().left(100), films.isEmpty() ? "gif" : "video", {}, {}, false, 0, images["fixed_width_still"]["url"].toString()};
            if (urlAllowed(QUrl(c.url))) cards << c;
        }
        return cards;
    }

    void loadThumb(const QString &address) {
        if (webThumbs.contains(address) || !urlAllowed(QUrl(address))) return;
        if (webThumbs.size() > 300) webThumbs.clear();
        auto *r = web.get(QNetworkRequest(QUrl(address)));
        connect(r, &QNetworkReply::finished, this, [=, this] {
            r->deleteLater();
            const QImage img = QImage::fromData(r->readAll());
            if (img.isNull()) return;
            webThumbs[address] = img;
            if (view != "search") return;
            for (int i = 0; i < list->count(); ++i)
                if (shown[i].thumb == address) list->item(i)->setData(CardPainter::Picture, img);
        });
    }

    // ---- playing ----

    Look look(bool soundOnly) const {
        return {soundOnly, sizes->checkedId(), randomSpot->isChecked() ? QPointF(-1, -1) : place(), target, effectBox->currentIndex()};
    }
    void submit(bool soundOnly) {
        const QString text = input->text().trimmed();
        if (text.isEmpty()) say(T("Вставь ссылку или напиши, что искать", "Paste a link or type what to search for", "Встав посилання або напиши, що шукати"));
        else if (isLink(text)) playLink(text, soundOnly);
        else search();
    }
    void playRow(QListWidgetItem *it) { playCard(shown[it->data(Qt::UserRole).toInt()]); }
    void playCard(const Card &c) {
        if (c.url.startsWith("file:")) sendFile(QUrl(c.url).toLocalFile(), c.title);
        else playLink(c.url, c.kind == "sound", c.title);
    }
    bool maySend() {
        if (people && sinceSent.isValid() && sinceSent.elapsed() < Server::MinPlayGapMs + 100) {
            say(T("Не так быстро: не чаще раза в секунду", "Not so fast: once a second at most", "Не так швидко: не частіше разу на секунду"));
            return false;
        }
        if (people) return true;
        say(T("Сначала войди в канал", "Join a channel first", "Спершу увійди в канал"));
        open("channel");
        return false;
    }
    void playLink(const QString &text, bool soundOnly, const QString &name = {}) {
        if (acceptInvite(text)) return;
        if (toUrl(text).isLocalFile()) return sendFile(toUrl(text).toLocalFile(), QFileInfo(toUrl(text).toLocalFile()).completeBaseName());
        if (!maySend()) return;
        const QUrl url = toUrl(text);
        if (!urlAllowed(url)) return say(T("Нужна ссылка, которая начинается с https://", "The link must start with https://", "Потрібне посилання, що починається з https://"));
        const QString fromUrl = url.fileName().isEmpty() ? url.host() : url.fileName();
        client.play(url, name.isEmpty() ? fromUrl : name, look(soundOnly));
        sinceSent.start();
        say(T("Отправлено, жду, пока у всех загрузится…", "Sent, waiting until everyone has loaded it…", "Надіслано, чекаю, поки в усіх завантажиться…"));
    }
    // Something dropped on the window or pasted: a file, a picture from a browser or Discord, a link.
    bool take(const QMimeData *m) {
        for (const QUrl &u : m->urls())
            if (u.isLocalFile()) return playLink(u.toString(), false), true;
        static const QRegularExpression img(R"re(<img[^>]*\ssrc\s*=\s*["'](https?://[^"']+))re", QRegularExpression::CaseInsensitiveOption);
        const QString picture = img.match(m->html()).captured(1).replace("&amp;", "&");
        if (!picture.isEmpty()) return playLink(picture, false), true;
        for (const QUrl &u : m->urls())
            if (u.scheme().startsWith("http")) return playLink(u.toString(QUrl::FullyEncoded), false), true;
        if (isLink(m->text())) return playLink(m->text(), false), true;
        const auto image = qvariant_cast<QImage>(m->imageData());
        if (image.isNull()) return false;
        QByteArray png;
        QBuffer out(&png);
        out.open(QIODevice::WriteOnly);
        image.save(&out, "PNG");
        const QString file = library.keepFile(png, "png");
        if (!file.isEmpty()) sendFile(QUrl(file).toLocalFile(), T("Картинка", "Picture", "Картинка"));
        return !file.isEmpty();
    }
    void pickFile() {
        const QString path = QFileDialog::getOpenFileName(this, T("Свой файл", "Your own file", "Свій файл"), {}, T("GIF, видео, звук (*.gif *.webp *.png *.jpg *.jpeg *.mp4 *.webm *.mov *.mp3 *.ogg *.opus *.wav *.m4a *.flac)", "GIF, video, sound (*.gif *.webp *.png *.jpg *.jpeg *.mp4 *.webm *.mov *.mp3 *.ogg *.opus *.wav *.m4a *.flac)", "GIF, відео, звук (*.gif *.webp *.png *.jpg *.jpeg *.mp4 *.webm *.mov *.mp3 *.ogg *.opus *.wav *.m4a *.flac)"));
        if (!path.isEmpty()) sendFile(path, QFileInfo(path).completeBaseName());
    }
    void sendFile(const QString &path, const QString &name) {
        if (!maySend()) return;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return say(T("Файл не открылся: ", "Could not open the file: ", "Файл не відкрився: ") + path);
        if (f.size() > MaxFileBytes) return say(T("Файл больше 10 МБ", "The file is larger than 10 MB", "Файл більший за 10 МБ"));
        const QByteArray bytes = f.readAll();
        if (Fetcher::playableMime(bytes).isEmpty()) return say(T("Это не GIF, не видео и не звук", "This is not a GIF, video or sound", "Це не GIF, не відео й не звук"));
        sent[name.left(100)] = QUrl::fromLocalFile(path).toString();
        client.sendFile(bytes, name, look(false));
        sinceSent.start();
        say(T("Отправляю файл…", "Sending the file…", "Надсилаю файл…"));
    }

    void connectClient() {
        client.onPeers = [this](int n) {
            people = n;
            if (!n) {
                clearScreen(); // the missed "start" will never come
                showPeople();
                return say(T("Нет связи с сервером, пробую снова…", "No connection to the server, trying again…", "Немає зв’язку із сервером, пробую знову…"));
            }
            showPeople();
            say(n == 1 ? T("В канале пока только ты. Отправь приглашение другу.", "Only you are in the channel so far. Send the invite to a friend.", "У каналі поки лише ти. Надішли запрошення другові.") : QString());
            if (!pending.isEmpty()) playUrl(std::exchange(pending, {}));
        };
        client.onPrepare = [this](const Play &p) {
            if (items.contains(p.id) || (!p.mine && !showOthers->isChecked()))
                return client.ready(p.id, false);
            QList<int> before; // mine are on other screens and take no room here
            for (auto it = items.cbegin(); it != items.cend(); ++it) if (it->play.mine == p.mine) before << it.key();
            if (before.size() >= MaxOnScreen) { // the oldest makes room
                const int oldest = *std::min_element(before.begin(), before.end());
                client.ready(oldest, false);
                removeGif(oldest);
            }
            if (p.mine && seriesNext < 0) seriesNext = p.id;
            Item &item = items[p.id];
            item.play = p;
            item.play.bytes.clear();
            item.card.title = p.name;
            item.card.url = !p.bytes.isEmpty() ? (p.mine ? sent.value(p.name) : QString()) : p.url.toString(QUrl::FullyEncoded);
            const int id = p.id;
            if (p.bytes.isEmpty()) return fetcher.get(p.url, p.look.soundOnly, [this, id](const Fetcher::Media &m) { loaded(id, m); });
            const QString mime = Fetcher::playableMime(p.bytes);
            loaded(id, {p.bytes, mime, mime.isEmpty() ? T("прислали неизвестный формат", "unknown format received", "надіслали невідомий формат") : ""});
        };
        client.onWatched = [this](int n) {
            watchers = n;
            source.want(n > 0 && client.me.share);
            showShare();
        };
        client.onScreen = [this](int, const QByteArray &jpeg) {
            const QImage img = ScreenSource::read(jpeg);
            if (img.isNull()) return;
            screenPicker->picture = img;
            screenPicker->update();
        };
        client.onMove = [this](int id, QPointF pos) {
            if (!items.contains(id)) return;
            items[id].play.look.pos = pos;
            if (items[id].overlay) items[id].overlay->moveTo(pos);
        };
        client.onSeek = [this](int id, bool paused, qint64 ms) {
            if (!items.contains(id)) return;
            items[id].moment = {client.now(), ms, paused};
            catchUp(id);
        };
        client.onStop = [this](int id) {
            delete items.take(id).overlay.data();
            coverGifs();
        };
        client.onStart = [this](int id, qint64 at) {
            if (!items.contains(id)) return;
            items[id].at = at;
            if (items[id].overlay && !items[id].overlay->onLoaded) schedule(id);
        };
    }

    void loaded(int id, const Fetcher::Media &m) {
        if (!items.contains(id)) return; // cleared meanwhile
        if (!m.error.isEmpty()) {
            items.remove(id);
            client.ready(id, false);
            seriesGone(id);
            return say(T("Не вышло: ", "Failed: ", "Не вийшло: ") + m.error);
        }
        Item &item = items[id];
        Look l = item.play.look;
        const bool picture = m.mime.startsWith("image/");
        if (picture) l.soundOnly = false;
        item.card.kind = picture ? "gif" : l.soundOnly || m.mime.startsWith("audio/") ? "sound" : "video";
        // Discord links stop working after about a day: keep a copy, and send that next time.
        const QString host = item.play.url.host();
        if (item.play.mine && m.bytes.size() <= MaxFileBytes && item.play.url.path().contains("attachments/")
            && (host.endsWith("discordapp.com") || host.endsWith("discordapp.net"))) {
            const QString copy = library.keepFile(m.bytes, QMimeDatabase().mimeTypeForName(m.mime).preferredSuffix());
            if (!copy.isEmpty()) item.card.url = copy;
        }
        static const bool showMine = qEnvironmentVariableIsSet("GIFPARTY_SHOW_MINE"); // local testing
        if (item.play.mine && !showMine) l.soundOnly = true; // it is for the friends; here only its card and its place
        auto *o = new Overlay(m.bytes, m.mime, l, gain(item), settings.value("gifSeconds", 0).toInt() * 1000, screen());
        item.overlay = o;
        connect(o, &QObject::destroyed, this, [this, id] {
            items.remove(id);
            coverGifs();
            client.ready(id, false); // a broken file never loads; the server ignores a second answer
            seriesGone(id);
        });
        if (const QString url = item.card.url; !url.isEmpty() && item.card.kind != "sound")
            o->onPreview = [this, url](const QImage &img) { // after the current frame: this may redraw the window
                QTimer::singleShot(0, this, [=, this] {
                    if (QFile::exists(library.thumbFile(url))) return;
                    library.saveThumb(url, img);
                    pictures.remove(library.thumbFile(url));
                    refresh();
                });
            };
        if (!item.play.mine && people > 2) o->tag = item.play.from; // between two friends it is clear anyway
        o->onPlaced = [this] { coverGifs(); };
        o->onLoaded = [this, id] {
            client.ready(id);
            if (!items.contains(id)) return;
            remember(items[id]);
            if (items[id].at >= 0) schedule(id);
        };
        o->load();
    }

    // ---- a series: several cards one after another ----

    int inSeries(const Card &c) const {
        for (int i = 0; i < series.size(); ++i) if (series[i].url == c.url) return i;
        return -1;
    }
    void toggleInSeries(const Card &c) {
        if (seriesAt >= 0) return say(T("Серия ещё идёт", "The series is still playing", "Серія ще триває"));
        if (const int i = inSeries(c); i >= 0) series.removeAt(i);
        else series << c;
        showSeries();
    }
    void showSeries() {
        const bool plays = seriesAt >= 0;
        seriesButton->setVisible(!series.isEmpty());
        seriesClear->setVisible(!series.isEmpty() && !plays);
        seriesButton->setText(plays ? QString(T("■ Стоп  %1 из %2", "■ Stop  %1 of %2", "■ Стоп  %1 з %2")).arg(seriesAt).arg(series.size())
                                    : QString(T("▶ Серия: %1", "▶ Series: %1", "▶ Серія: %1")).arg(series.size()));
        if (!plays && pages->currentIndex() == CardsPage) fillCards(); // the numbers on the cards
    }
    void startSeries() {
        if (!people) return void(maySend()); // says why
        seriesAt = 0;
        nextInSeries();
    }
    // Sends the card at seriesAt. The one before it stays until this one appears.
    void nextInSeries() {
        if (seriesAt < 0) return;
        if (seriesAt >= series.size()) return endSeries(true);
        const qint64 wait = sinceSent.isValid() ? Server::MinPlayGapMs + 100 - sinceSent.elapsed() : 0;
        if (wait > 0) return seriesTimer.start(int(wait));
        const Card c = series[seriesAt];
        if (seriesNext > 0 && items.contains(seriesNext)) removeGif(std::exchange(seriesNext, 0)); // took too long
        ++seriesAt;
        showSeries();
        seriesNext = -1; // sent, its number is not known yet
        sinceSent.invalidate();
        playCard(c);
        if (!sinceSent.isValid()) seriesNext = 0; // could not be sent, for example the file is gone
        seriesTimer.start(seriesNext ? SeriesPatienceMs : 0);
    }
    void seriesStarted(int id) {
        seriesNext = 0;
        const int before = std::exchange(seriesNow, id);
        if (before) removeGif(before);
        if (items.contains(id) && items[id].overlay && items[id].overlay->endless()) seriesTimer.start(SeriesGifMs);
        else seriesTimer.stop(); // a video or a sound goes on to its end
    }
    // It has ended, was taken away or could not be loaded.
    void seriesGone(int id) {
        if (seriesAt < 0 || (id != seriesNow && id != seriesNext)) return;
        (id == seriesNow ? seriesNow : seriesNext) = 0;
        if (!seriesNext) seriesTimer.start(0);
    }
    void endSeries(bool clear) {
        if (seriesAt < 0) return;
        seriesAt = -1;
        seriesTimer.stop();
        const int now = std::exchange(seriesNow, 0), next = std::exchange(seriesNext, 0);
        if (clear) for (int id : {now, next}) if (items.contains(id)) removeGif(id);
        showSeries();
    }

    // ---- moving what is on the screen ----

    // While this window is in use the mouse can take the GIFs; in a game clicks go through them.
    void coverGifs() {
        QList<std::pair<int, QRect>> rects;
        QScreen *scr = nullptr;
        if (isActiveWindow() || grip.isActiveWindow() || grip.dragging()) { // some desktops activate it when it opens
            QList<int> ids = items.keys();
            std::sort(ids.begin(), ids.end());
            for (int id : ids) if (const auto &o = items[id].overlay; o && !o->where().isEmpty()) scr = o->onScreen();
            for (int id : ids) if (const auto &o = items[id].overlay; o && !o->where().isEmpty() && o->onScreen() == scr) rects << std::pair{id, o->where()};
        }
        grip.cover(scr, rects);
    }
    // Mine moves for everyone, a friend's one only here.
    void moveGif(int id, QPointF pos) {
        Item &item = items[id];
        item.play.look.pos = pos;
        if (item.overlay) item.overlay->moveTo(pos);
        if (!item.play.mine) return;
        unsent[id] = pos;
        if (!moveTimer.isActive()) sendMoves();
    }
    void sendMoves() {
        if (unsent.isEmpty()) return;
        const auto moves = std::exchange(unsent, {});
        for (auto it = moves.begin(); it != moves.end(); ++it) client.move(it.key(), it.value());
        moveTimer.start(); // the next ones wait; the last one is never lost
    }
    void removeGif(int id) {
        const Item item = items.take(id);
        if (item.play.mine) client.stop(id);
        if (auto *o = item.overlay.data()) o->finish(); // later: the click that removes it is still being handled
        coverGifs();
    }

    void remember(const Item &item) {
        if (!item.card.url.isEmpty()) { // a friend's file cannot be played again later
            played.removeIf([&](const Card &c) { return c.url == item.card.url; });
            played.prepend(item.card);
            if (played.size() > Library::MaxRecent) played.removeLast();
        }
        if (item.play.mine) {
            library.markPlayed(item.card);
            saveLibrary();
        }
        const bool sound = item.card.kind == "sound";
        if (!item.play.mine)
            say((item.play.from.isEmpty() ? T("Прислали", "Received", "Надіслали") : item.play.from) + ": " + item.card.title + (sound ? QString() : T(". Можно двигать мышью по экрану", ". You can drag it around the screen", ". Можна рухати мишею по екрану")));
        else if (people < 2)
            say(T("В канале только ты, никто этого не увидит", "Only you are in the channel, nobody will see it", "У каналі лише ти, ніхто цього не побачить"));
        else
            say(T("У друзей: ", "On friends’ screens: ", "У друзів: ") + item.card.title + (sound ? QString() : T(". Двигай на экранчике слева, Esc убирает", ". Move it on the little screen, Esc removes it", ". Рухай на екранчику ліворуч, Esc прибирає")));
        refresh();
    }

    void schedule(int id) {
        QPointer<Overlay> o = items[id].overlay;
        const qint64 at = items[id].at;
        QTimer::singleShot(int(std::max<qint64>(0, at - client.now())), Qt::PreciseTimer, this, [=, this] {
            if (!o || !items.contains(id)) return; // taken away meanwhile
            o->begin(client.now() - at);
            catchUp(id);
            if (id == seriesNext) seriesStarted(id);
        });
    }

    // Goes to the moment the sender chose; also when that was before it started here.
    void catchUp(int id) {
        const Item &i = items[id];
        if (i.moment.when >= 0 && i.overlay) i.overlay->seek(i.moment.paused, i.moment.ms + (i.moment.paused ? 0 : client.now() - i.moment.when));
    }

    // ---- pause and seek of what I have sent ----

    QWidget *buildPlayer() {
        player = new QWidget;
        auto *row = new QHBoxLayout(player);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(10);
        pauseButton = tool({});
        pauseButton->setToolTip(T("Пауза у всех", "Pause for everyone", "Пауза в усіх"));
        pauseButton->setAccessibleName(pauseButton->toolTip());
        seekBar = new QSlider(Qt::Horizontal);
        seekBar->setAccessibleName(T("Перемотка у всех", "Seek for everyone", "Перемотування в усіх"));
        seekBar->setToolTip(seekBar->accessibleName());
        seekBar->setSingleStep(5000);
        seekTime = new QLabel;
        row->addWidget(pauseButton);
        row->addWidget(seekBar, 1);
        row->addWidget(seekTime);
        connect(pauseButton, &QPushButton::clicked, this, [this] {
            if (auto *o = playing()) seekMine(!o->paused(), o->position());
        });
        connect(seekBar, &QSlider::sliderReleased, this, [this] { seekTo(seekBar->value()); });
        connect(seekBar, &QSlider::valueChanged, this, [this](int ms) {
            if (!seekBar->isSliderDown()) seekTo(ms); // keys, the wheel, a click beside the handle
        });
        player->hide();
        return player;
    }
    // The newest video or sound of mine that can be paused.
    Overlay *playing(int *which = nullptr) const {
        int last = 0;
        for (auto it = items.cbegin(); it != items.cend(); ++it)
            if (it->play.mine && it->overlay && it->overlay->seekable()) last = std::max(last, it.key());
        if (which) *which = last;
        return last ? items[last].overlay.data() : nullptr;
    }
    void seekTo(int ms) { if (auto *o = playing()) seekMine(o->paused(), ms); }
    void seekMine(bool paused, qint64 ms) {
        int id = 0;
        auto *o = playing(&id);
        o->seek(paused, ms);
        client.seek(id, paused, ms);
        showPlayer();
    }
    void showPlayer() {
        const auto *o = playing();
        player->setVisible(o);
        if (!o) return;
        const auto clock = [](qint64 ms) { return QString("%1:%2").arg(ms / 60000).arg(ms / 1000 % 60, 2, 10, QChar('0')); };
        const Theme t = theme(themeName());
        pauseButton->setIcon(drawIcon(o->paused() ? "play" : "pause", t.text, 18));
        if (!seekBar->isSliderDown()) {
            const QSignalBlocker quiet(seekBar);
            seekBar->setRange(0, int(o->duration()));
            seekBar->setPageStep(int(o->duration() / 10));
            seekBar->setValue(int(o->position()));
        }
        seekTime->setText(clock(seekBar->value()) + " / " + clock(o->duration()));
    }

    float gain(const Item &i) const {
        const bool heard = i.play.mine ? i.card.kind == "sound" : hearOthers->isChecked(); // no sound without its picture
        return heard ? volume->value() / 100.f : 0.f;
    }
    void updateVolume() {
        for (auto &i : items) if (i.overlay) i.overlay->setVolume(gain(i));
    }

    // ---- channel ----

    // The last server that is not on this computer; an invite brings one along.
    QString home() const {
        const QString now = settings.value("server").toString();
        return settings.value("home", isLocal(now) ? QString() : now).toString();
    }
    void createChannel() {
        if (serverEdit->text().trimmed().isEmpty()) {
            more->setChecked(true);
            serverEdit->setFocus();
            return say(T("Нужен сервер: впиши его адрес или держи его на этом компьютере", "A server is needed: enter its address or run it on this computer", "Потрібен сервер: впиши його адресу або тримай його на цьому комп’ютері"));
        }
        QString code;
        for (int i = 0; i < 12; ++i) code += "abcdefghjkmnpqrstuvwxyz23456789"[QRandomGenerator::system()->bounded(31)];
        channelEdit->setText(code);
        join();
        if (joined()) copyInvite();
    }
    // Joins if this is an invite: server address, # and the code.
    bool acceptInvite(const QString &text) {
        QUrl url(text.trimmed());
        const QString code = url.fragment();
        url.setFragment({});
        if (code.isEmpty() || (url.scheme() != "ws" && url.scheme() != "wss")) return false;
        serverEdit->setText(url.toString());
        channelEdit->setText(code);
        inviteEdit->clear();
        input->clear();
        join();
        open("channel");
        return true;
    }
    bool joined() const { return !settings.value("channel").toString().isEmpty(); }
    void leaveChannel() {
        clearScreen();
        client.close();
        channelEdit->clear();
        shareScreen(false);
        settings.remove("channel");
        target = people = 0;
        targetName.clear();
        showPeople();
        say(T("Ты вышел из канала", "You left the channel", "Канал залишено"));
    }
    void join() {
        const QUrl url(serverEdit->text().trimmed());
        const QString code = channelEdit->text().trimmed();
        if ((url.scheme() != "ws" && url.scheme() != "wss") || url.host().isEmpty() || code.isEmpty())
            return say(T("Нужны адрес сервера (ws:// или wss://) и код канала", "Enter the server address (ws:// or wss://) and the channel code", "Потрібні адреса сервера (ws:// або wss://) і код каналу"));
        settings.setValue("server", serverEdit->text().trimmed());
        if (!localServer()) settings.setValue("home", settings.value("server"));
        const QString last = settings.value("channel").toString();
        settings.setValue("channel", code);
        clearScreen();
        played.clear();
        target = people = 0;
        targetName.clear();
        const bool share = settings.value("share").toString() == code || (client.me.share && last == code);
        if (!share) shareScreen(false);
        client.me = {0, settings.value("name").toString(), screen()->size(), client.me.share};
        if (share) shareScreen(true);
        client.open(url, code);
        showPeople();
        showChannel(T("Подключаюсь…", "Connecting…", "Під’єднуюся…"), theme(themeName()).dim);
        say(T("Подключаюсь…", "Connecting…", "Під’єднуюся…"));
        refresh();
    }
    void host(bool on) {
        settings.setValue("host", on);
        if (!on) {
            server.reset();
            if (joined() && localServer()) leaveChannel(); // that channel lived here
            serverEdit->setText(home());
            return;
        }
        server = std::make_unique<Server>();
        if (!server->listen(Server::DefaultPort)) {
            say(T("Сервер не запустился: ", "The server did not start: ", "Сервер не запустився: ") + server->error());
            server.reset();
            hostBox->setChecked(false);
            return;
        }
        serverEdit->setText(QString("ws://localhost:%1").arg(Server::DefaultPort));
        say(T("Сервер работает на этом компьютере", "The server is running on this computer", "Сервер працює на цьому комп’ютері"));
    }
    bool localServer() const { return isLocal(settings.value("server").toString()); }
    static bool isLocal(const QString &address) {
        const QString name = QUrl(address).host();
        return name == "localhost" || name == "127.0.0.1";
    }
    QString invite() const {
        QUrl url(settings.value("server").toString());
        if (localServer()) url.setHost(lanAddress());
        url.setFragment(settings.value("channel").toString());
        return url.toString(QUrl::FullyEncoded);
    }
    void copyInvite() {
        QApplication::clipboard()->setText(invite());
        copyButton->setText(T("Скопировано", "Copied", "Скопійовано"));
        QTimer::singleShot(2000, copyButton, [b = copyButton] { b->setText(copyText()); });
        say(localServer() ? T("Приглашение скопировано. Оно работает в твоей локальной сети; для интернета сними галочку «Держать сервер на этом компьютере».", "Invite copied. It works in your local network; for the internet untick “Run the server on this computer”.", "Запрошення скопійовано. Воно працює у твоїй локальній мережі; для інтернету зніми позначку «Тримати сервер на цьому комп’ютері».")
                          : T("Приглашение скопировано, отправь его друзьям", "Invite copied, send it to your friends", "Запрошення скопійовано, надішли його друзям"));
    }
    static QString copyText() { return T("Скопировать приглашение", "Copy the invite", "Скопіювати запрошення"); }
    static QString lanAddress() {
        for (const auto &i : QNetworkInterface::allInterfaces()) {
            const bool real = i.type() == QNetworkInterface::Ethernet || i.type() == QNetworkInterface::Wifi;
            const bool bridge = i.name().startsWith("docker") || i.name().startsWith("br-") || i.name().startsWith("veth") || i.name().startsWith("virbr");
            if (!real || bridge || !(i.flags() & QNetworkInterface::IsRunning)) continue;
            for (const auto &a : i.addressEntries())
                if (a.ip().protocol() == QAbstractSocket::IPv4Protocol && !a.ip().isLinkLocal()) return a.ip().toString();
        }
        return "localhost";
    }
    void showPeople() {
        fillFriends();
        const Theme t = theme(themeName());
        outside->setVisible(!joined());
        inside->setVisible(joined());
        copyButton->setText(copyText());
        if (joined()) inviteShown->setText(invite());
        inviteShown->setCursorPosition(0);
        peopleTitle->setText(people == 1 ? T("Канал готов, здесь пока только ты", "The channel is ready, only you are here", "Канал готовий, тут поки лише ти")
                             : people    ? QString(T("В канале: %1", "In the channel: %1", "У каналі: %1")).arg(people)
                                         : T("Подключаюсь к каналу…", "Connecting to the channel…", "Під’єднуюся до каналу…"));
        if (people) showChannel(T("В канале: %1", "In channel: %1", "У каналі: %1").arg(people), t.mint);
        else if (!joined()) showChannel(T("Нет канала", "No channel", "Немає каналу"), t.dim);
        else showChannel(T("Нет связи", "Offline", "Немає зв’язку"), t.accent);
    }
    void showChannel(const QString &text, const QString &dot) {
        QPixmap px(12, 12);
        px.fill(Qt::transparent);
        QPainter p(&px);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(dot));
        p.drawEllipse(1, 1, 10, 10);
        p.end();
        channelButton->setIcon(px);
        channelButton->setText(text);
    }

    // ---- look ----

    QString themeName() const { return settings.value("theme", "midnight").toString(); }
    void showTheme() {
        const Theme t = theme(themeName());
        volumeIcon->setPixmap(drawIcon("volume", t.dim, 18));
        cardPainter->t = t;
        fileButton->setIcon(drawIcon("file", t.text, 18));
        showPlace();
        showPeople();
        if (!view.isEmpty()) refresh();
    }
    void say(const QString &text) { status->setText(text.isEmpty() ? text : "● " + text); }

    QMediaPlayer warmUp; // the first player takes ~0.5 s to create: spend it at startup
    QSettings settings;
    Library library;
    Hotkeys hotkeys;
    std::unique_ptr<Server> server;
    Fetcher fetcher;
    QNetworkAccessManager web; // search and thumbnails: not dropped by clearScreen()
    QHash<int, Item> items;
    Client client;

    QString view, pending, foundFor; // foundFor: the words behind `found`
    QList<Card> shown, found, played;
    QHash<QString, QString> sent; // name of my file -> where it is
    QHash<QString, QImage> webThumbs;
    QHash<QString, QImage> pictures;
    QCache<QUrl, QByteArray> previews{40 * 1024}; // in KB
    QPointer<QNetworkReply> previewLoad;
    std::unique_ptr<QMovie> movie;
    QPoint pressedAt;
    QTimer typing, hovering, moveTimer, seriesTimer, playerTimer;
    QHash<int, QPointF> unsent;
    QList<Card> series;
    int seriesAt = -1, seriesNow = 0, seriesNext = 0; // the card to send next, -1: not playing; ids of what is shown and of what is on its way
    Grip grip;
    QElapsedTimer sinceSent;
    int people = 0, searchId = 0, foundAt = Tenor, target = 0; // target: Person::id, 0 is everyone
    QString targetName;
    QPushButton *more, *shareButton, *updateButton, *seriesButton, *seriesClear, *pauseButton;
    int watched = 0, watchers = 0; // whose screen I see; how many see mine
    ScreenSource source;
    bool filling = false;

    QTreeWidget *side;
    QStackedWidget *pages;
    QLineEdit *input, *keyEdit, *inviteEdit, *serverEdit, *channelEdit, *inviteShown;
    QToolButton *playButton;
    QPushButton *channelButton, *fileButton, *copyButton, *randomSpot;
    ScreenPicker *screenPicker;
    CardPainter *cardPainter;
    QWidget *ideas, *outside, *inside, *player;
    QFrame *composer;
    QButtonGroup *kinds, *wanted, *sizes;
    QCheckBox *hostBox, *showOthers, *hearOthers, *shareBox;
    QComboBox *themeBox, *languageBox, *friendBox, *effectBox, *randomFrom;
    QListWidget *list = nullptr;
    QLabel *heading, *empty, *status, *volumeIcon, *dropHint, *peopleTitle, *friendHint, *seekTime;
    QSlider *volume, *seekBar;
    QSystemTrayIcon *tray = nullptr;
};
