#!/usr/bin/env bash
# Installs the GIF Party server on Ubuntu 24.04 behind Caddy, which adds HTTPS.
#   ./server/install.sh <host name> [public port, 8443 by default]
# Also open TCP 80 (certificates) and the public port in the cloud provider's panel.
set -euo pipefail
host=${1:?host name, for example gifparty.duckdns.org}
port=${2:-8443}
cd "$(dirname "$0")/.."
[[ $host =~ ^[A-Za-z0-9.-]+$ && $port =~ ^[0-9]+$ ]] || { echo "bad host or port"; exit 1; }

for p in 80 "$port"; do
    if sudo ss -ltnpH "sport = :$p" | grep -v caddy | grep -q .; then echo "port $p is taken by another program"; exit 1; fi
done
conf=/etc/caddy/Caddyfile # rewritten below: only when it is ours or Caddy's sample, with no other site in it
if [ -f $conf ] && { ! grep -qE 'gifparty|/usr/share/caddy' $conf || [ "$(grep -cE '^[^#[:space:]].*\{' $conf)" -gt 1 ]; }; then
    echo "/etc/caddy/Caddyfile is already in use; add the site by hand"; exit 1
fi

sudo apt-get update -q
# NEEDRESTART_MODE=l: only list services that use updated libraries, never restart them
sudo NEEDRESTART_MODE=l apt-get install -yq --no-install-recommends g++ make qt6-base-dev qt6-websockets-dev caddy
mkdir -p build/server
(cd build/server && qmake6 ../../server/server.pro && make)
sudo install -m 755 build/server/gifparty-server /usr/local/bin/gifparty-server

sudo tee /etc/systemd/system/gifparty.service >/dev/null <<UNIT
[Unit]
Description=GIF Party channel server
After=network.target

[Service]
ExecStart=/usr/local/bin/gifparty-server 28765 127.0.0.1
Restart=always
RestartSec=3
DynamicUser=yes
MemoryMax=1G
LimitNOFILE=4096
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateDevices=yes
RestrictAddressFamilies=AF_INET AF_INET6 AF_UNIX

[Install]
WantedBy=multi-user.target
UNIT
sudo tee /etc/caddy/Caddyfile >/dev/null <<CADDY
# gifparty
$host:$port {
	reverse_proxy 127.0.0.1:28765
}
CADDY

# Oracle's images reject everything that is not listed; add our ports without touching the other rules.
if sudo iptables -S INPUT | grep -q -- '-j REJECT'; then
    for p in 80 "$port"; do
        sudo iptables -C INPUT -p tcp --dport "$p" -m state --state NEW -j ACCEPT 2>/dev/null \
            || sudo iptables -I INPUT -p tcp --dport "$p" -m state --state NEW -j ACCEPT
    done
    if command -v netfilter-persistent >/dev/null; then sudo netfilter-persistent save; else echo "WARNING: firewall rules will be lost on reboot"; fi
fi

sudo systemctl daemon-reload
sudo systemctl enable gifparty caddy
sudo systemctl restart gifparty caddy
sleep 2
systemctl is-active gifparty caddy
echo "Server address for the program: wss://$host:$port"
