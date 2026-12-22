#!/bin/bash
# The Linux updater: update.sh <gifparty 1.x>. A copy of it must replace itself with the "99.0.0" served here, and refuse a damaged one.
set -e
app=$(realpath "$1"); t=$(mktemp -d); port=18099
trap 'kill $web $first $second 2>/dev/null; rm -rf "$t"' EXIT
mkdir -p "$t/bin" "$t/new/usr/bin" "$t/www"
cat > "$t/new/usr/bin/gifparty" <<NEW
#!/bin/sh
[ "\$1" = --version ] && echo "gifparty 99.0.0" || touch "$t/started"
NEW
chmod +x "$t/new/usr/bin/gifparty"
name=gifparty-linux-$(uname -m | sed 's/aarch64/arm64/').tar.gz
tar -czf "$t/www/$name" -C "$t/new" usr
json() { echo "{\"tag_name\":\"v99.0.0\",\"assets\":[{\"name\":\"$name\",\"browser_download_url\":\"http://127.0.0.1:$port/$name\",\"digest\":\"sha256:$1\"}]}" > "$t/www/latest.json"; }
python3 -I -m http.server $port --bind 127.0.0.1 --directory "$t/www" >/dev/null 2>&1 & web=$!
export GIFPARTY_ALLOW_HTTP=1 GIFPARTY_UPDATE_URL=http://127.0.0.1:$port/latest.json QT_QPA_PLATFORM=offscreen XDG_CONFIG_HOME=$t/config XDG_DATA_HOME=$t/data
sleep 1
install -m755 "$app" "$t/bin/gifparty"

json 0000
"$t/bin/gifparty" --update 2>/dev/null & first=$!
sleep 4
cmp "$app" "$t/bin/gifparty" && kill -0 $first && [ ! -e "$t/started" ] || { echo "a damaged update was taken"; exit 1; }
kill $first; sleep 1

json "$(sha256sum "$t/www/$name" | cut -d' ' -f1)"
"$t/bin/gifparty" --update 2>/dev/null & second=$!
for i in $(seq 15); do [ -e "$t/started" ] && break; sleep 1; done
[ -e "$t/started" ] && cmp "$t/new/usr/bin/gifparty" "$t/bin/gifparty" && ! kill -0 $second 2>/dev/null || { echo "the update did not take place"; exit 1; }
echo "updater OK"
