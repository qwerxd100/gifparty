<div align="center">

<img src="gifparty.svg" width="96" alt="">

# GIF Party

GIF, видео и звуки появляются поверх всего на экранах друзей, у всех в один момент.

[![Сборка](https://github.com/qwerxd100/gifparty/actions/workflows/build.yml/badge.svg)](https://github.com/qwerxd100/gifparty/actions/workflows/build.yml)
[![Версия](https://img.shields.io/github/v/release/qwerxd100/gifparty?label=версия&color=d97757)](https://github.com/qwerxd100/gifparty/releases/latest)

**[Скачать для Windows](https://github.com/qwerxd100/gifparty/releases/latest/download/gifparty-setup.exe)** или [другие файлы](https://github.com/qwerxd100/gifparty/releases/latest)

![Окно программы](docs/screenshot.png)

</div>

*Paste a link and the GIF pops up on top of everything on your friends' screens, at the same moment for all. Windows and Linux (niri, KDE, Hyprland, Sway, X11). The interface is in English, Russian and Ukrainian. C++20, Qt 6.*

## Что умеет

- **Показать всем или одному.** Выбери друга, и миниатюра станет экраном в его пропорциях: поставь на нём GIF куда угодно и двигай, пока она играет.
- **Почти любые ссылки.** GIF, WebP, MP4, WebM, MP3, страницы Tenor, Giphy и других сайтов, вложения Discord. YouTube и TikTok через [yt-dlp](https://github.com/yt-dlp/yt-dlp).
- **Свои файлы** до 10 МБ: кнопкой, перетаскиванием в окно или через Ctrl+V.
- **Поиск GIF и стикеров** через Tenor сразу, без ключей. Если Tenor не ответит, программа сама ищет на Giphy.
- **Поиск видео и звуков:** клипы со звуком с Giphy и звуки с MyInstants, тоже без ключей и лишних программ.
- **Общая пауза и перемотка:** видео или звук, который ты включил, останавливается и перематывается сразу у всех.
- **Видно, от кого:** когда в канале трое и больше, на GIF написано имя отправителя.
- **10 эффектов:** влетает, падает, выпрыгивает, раскручивается, проявляется, трясётся, летает как логотип DVD, прыгает, качается, пульсирует. Выбираются под миниатюрой экрана, она же показывает, как это выглядит.
- **Серия GIF:** нажми «+» на нескольких карточках, потом «▶ Серия», и они пройдут одна за другой.
- **Библиотека:** недавние, избранное, папки, звуки.
- **Экран друга вживую.** Если друг разрешит показ в «Друзьях», в миниатюре видно, что у него на экране, и GIF ложится точно куда надо. По умолчанию показ выключен, включённый всегда заметен в окне программы.
- **Не мешает играть:** клики проходят сквозь GIF. Когда окно программы активно, чужую GIF можно подвинуть мышью. Esc убирает всё.
- **Обновляется сама:** когда выходит новая версия, в окне появляется кнопка «Обновить».

## Установка

**Windows 10/11:** скачай `gifparty-setup.exe` из Releases и запусти, права администратора не нужны. Программа не подписана, поэтому Windows может один раз предупредить: «Подробнее» → «Выполнить в любом случае». Без установки: `gifparty-windows-x64.zip`.

**Arch Linux, CachyOS, Manjaro:**

```bash
git clone https://github.com/qwerxd100/gifparty && cd gifparty && makepkg -si
```

Обновить: `git pull && makepkg -si` в той же папке (кнопка в программе откроет страницу релиза). Удалить: `sudo pacman -R gifparty`.

На других дистрибутивах нужны Qt 6 (base, websockets, multimedia, svg, imageformats) и layer-shell-qt, затем `qmake6 gifparty.pro PREFIX=/usr && make && sudo make install`. Оверлей работает через layer-shell (niri, KDE, Hyprland, Sway), на X11 обычным окном, на GNOME через XWayland.

## Как начать

1. Нужен сервер: [свой в интернете](#свой-сервер-в-интернете) или на одном из компьютеров в общей сети («Друзья» → «Свой сервер…» → «Держать сервер на этом компьютере»). Один человек открывает «Друзья» и жмёт «Создать канал». Приглашение уже в буфере обмена, осталось отправить его друзьям.
2. Остальные вставляют приглашение и жмут «Войти».
3. Выбери GIF в «Найти GIF», вставь ссылку или перетащи файл в окно.

## Свой сервер в интернете

Хватит самой слабой машины: на 100 человек уходит около 40 МБ памяти. На Ubuntu 24.04:

    git clone https://github.com/qwerxd100/gifparty && cd gifparty
    ./server/install.sh имя.домена 8443

Скрипт соберёт сервер без окна, поставит его службой `gifparty` и включит Caddy, который сам получает сертификат. У провайдера нужно открыть порты TCP 80 и 8443. Своего домена не нужно: подойдёт `1-2-3-4.sslip.io`, где цифры это адрес сервера. В программе он указывается в «Друзья» → «Свой сервер…»: `wss://имя.домена:8443`. Друзьям вводить его не нужно, адрес уже есть в приглашении.

## Горячие клавиши

На Windows: правый клик по карточке → «Назначить клавишу». На Linux клавиши назначает система, программа копирует готовую команду. Для niri:

    binds {
        Mod+F6 { spawn "gifparty" "--play" "https://…"; }
        Mod+F7 { spawn "gifparty" "--clear"; }
        Mod+F8 { spawn "gifparty" "--again"; }
        Mod+F9 { spawn "gifparty" "--remove-last"; }
        Mod+F10 { spawn "gifparty" "--random" "Мемы"; }
    }

`--again` повторяет последнюю, `--remove-last` убирает твою последнюю GIF у друзей, `--random` берёт случайную из папки (`""` это избранное). На Windows эти же клавиши назначаются в настройках.

## Тесты

    mkdir -p build/net build/ui
    (cd build/net && qmake6 ../../tests/test.pro && make && ./nettest)
    (cd build/ui && qmake6 ../../tests/ui.pro && make && QT_QPA_PLATFORM=offscreen ./uitest)

Как всё устроено и что проверено: [NOTES.md](NOTES.md).

## Лицензия

[MIT](LICENSE)
