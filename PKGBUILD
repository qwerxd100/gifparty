# Builds this checkout: git clone …, then makepkg -si. To update: git pull && makepkg -si
pkgname=gifparty
pkgver=$(sed -n 's/^VERSION = //p' "${startdir:-.}/gifparty.pro")
pkgrel=1
pkgdesc="GIFs, videos and sounds on top of everything on your friends' screens"
arch=(x86_64 aarch64)
url=https://github.com/qwerxd100/gifparty
license=(MIT)
depends=(qt6-base qt6-websockets qt6-multimedia qt6-multimedia-ffmpeg qt6-svg qt6-imageformats layer-shell-qt)
optdepends=('yt-dlp: links to YouTube, TikTok and similar sites')
options=(!debug)

build() {
  qmake6 "$startdir/gifparty.pro" PREFIX=/usr
  make
}
package() {
  make INSTALL_ROOT="$pkgdir" install
  install -Dm644 "$startdir/LICENSE" "$pkgdir/usr/share/licenses/$pkgname/LICENSE"
}
