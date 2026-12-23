#!/usr/bin/env bash
# Signs and publishes the draft that GitHub has built: sign-release.sh v1.7.3 news.md
# The key never leaves this computer. Without it nobody can send an update to installed programs, so keep a copy of it.
set -euo pipefail
tag=$1 news=$2 key=${GIFPARTY_KEY:-$HOME/.local/share/gifparty-release/key.pem} repo=qwerxd100/gifparty
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
[ "$(gh release view "$tag" -R $repo --json isDraft -q .isDraft)" = true ] || { echo "$tag is not a draft"; exit 1; }
[ "$(openssl rsa -in "$key" -noout -modulus | cut -d= -f2 | xxd -r -p | base64 -w0)" = "$(sed -n 's/^    "\(.*\)";$/\1/p' "$(dirname "$0")/signature.h")" ] || { echo "this is not the key the program knows"; exit 1; }
cp "$news" "$t/news.md"; echo >> "$t/news.md"
gh release view "$tag" -R $repo --json assets -q '.assets[]|.name+" "+.digest' > "$t/files"
for need in gifparty-setup.exe gifparty-linux-x86_64.tar.gz; do grep -qE "^$need sha256:[0-9a-f]{64}$" "$t/files" || { echo "no $need with a checksum"; exit 1; }; done
while read -r name digest; do
    echo "<!-- $name $(printf %s "$tag $name $digest" | openssl dgst -sha256 -sign "$key" | base64 -w0) -->"
done < "$t/files" >> "$t/news.md"
gh release edit "$tag" -R $repo --draft=false --latest --notes-file "$t/news.md"
