#!/bin/bash
# The Linux updater: update.sh <gifparty 1.x>. A copy of it must replace itself with the "99.0.0" served here, and refuse one that is damaged or not signed for this version.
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
openssl genpkey -quiet -algorithm RSA -pkeyopt rsa_keygen_bits:3072 -out "$t/key.pem"
json() { # <sha256> [text to sign instead of the right one]
    sig=$(printf %s "${2:-v99.0.0 $name sha256:$1}" | openssl dgst -sha256 -sign "$t/key.pem" | base64 -w0)
    echo "{\"tag_name\":\"v99.0.0\",\"body\":\"News <!-- $name $sig -->\",\"assets\":[{\"name\":\"$name\",\"browser_download_url\":\"http://127.0.0.1:$port/$name\",\"digest\":\"sha256:$1\"}]}" > "$t/www/latest.json"
}
python3 -I -m http.server $port --bind 127.0.0.1 --directory "$t/www" >/dev/null 2>&1 & web=$!
export GIFPARTY_ALLOW_HTTP=1 GIFPARTY_UPDATE_URL=http://127.0.0.1:$port/latest.json QT_QPA_PLATFORM=offscreen XDG_CONFIG_HOME=$t/config XDG_DATA_HOME=$t/data
sleep 1
install -m755 "$app" "$t/bin/gifparty"
GIFPARTY_UPDATE_KEY=$(openssl rsa -in "$t/key.pem" -noout -modulus | cut -d= -f2 | xxd -r -p | base64 -w0); export GIFPARTY_UPDATE_KEY
sum=$(sha256sum "$t/www/$name" | cut -d' ' -f1)

refused() { # <what>
    "$t/bin/gifparty" --update 2>/dev/null & first=$!
    sleep 4
    cmp "$app" "$t/bin/gifparty" && kill -0 $first && [ ! -e "$t/started" ] || { echo "taken: $1"; exit 1; }
    kill $first; sleep 1
}
json 0000; refused "a damaged file"
json "$sum" "v98.0.0 $name sha256:$sum"; refused "a file signed for another version"

json "$sum"
"$t/bin/gifparty" --update 2>/dev/null & second=$!
for i in $(seq 15); do [ -e "$t/started" ] && break; sleep 1; done
[ -e "$t/started" ] && cmp "$t/new/usr/bin/gifparty" "$t/bin/gifparty" && ! kill -0 $second 2>/dev/null || { echo "the update did not take place"; exit 1; }
echo "updater OK"
