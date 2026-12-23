#!/usr/bin/env bash
# Installs or updates the towns hub as a systemd service, and can give it an address in Caddy.
#
#   sudo ./install.sh                         the service only, on 127.0.0.1:18080
#   sudo ./install.sh --caddy online.example  also adds that site to /etc/caddy/Caddyfile and reloads Caddy
#
# A file hub.env beside this one replaces /etc/chronicle-hub.env. Run it again to update: players connect again by themselves,
# and the walks stay. The Caddyfile is backed up before it is changed and put back if Caddy does not accept the result. No other
# service is stopped or restarted.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SITE=""
CADDYFILE=/etc/caddy/Caddyfile
ENV_FILE=/etc/chronicle-hub.env

die() { echo "stopped: $*" >&2; exit 1; }
say() { printf '\n== %s\n' "$*"; }

case "${1:-}" in
    "") ;;
    --caddy) SITE="${2:-}"; [[ "$SITE" =~ ^[a-z0-9.-]+\.[a-z]+$ ]] || die "--caddy needs a host name" ;;
    *) die "usage: install.sh [--caddy HOST]" ;;
esac

say "Checks"
[ "$(id -u)" = 0 ] || die "run it as root"
python3 -c 'import sys; sys.exit(sys.version_info < (3, 11))' || die "Python 3.11 or newer is needed"
if ! systemctl is-active --quiet chronicle-hub; then
    [ -z "$(ss -Hltn "sport = :18080")" ] || die "port 18080 is in use by something else"
fi
if [ -n "$SITE" ]; then
    command -v caddy >/dev/null && [ -f "$CADDYFILE" ] || die "Caddy or $CADDYFILE is missing"
    getent ahosts "$SITE" >/dev/null || die "$SITE does not resolve"
fi
echo ok

say "Service"
install -d -m 755 /opt/chronicle-hub
install -m 644 "$HERE/hub.py" "$HERE/ghosts.py" "$HERE/scores.py" "$HERE/days.py" "$HERE/chests.py" /opt/chronicle-hub/
install -m 644 "$HERE/chronicle-hub.service" /etc/systemd/system/chronicle-hub.service
[ ! -f "$HERE/hub.env" ] || install -m 600 "$HERE/hub.env" "$ENV_FILE"
systemctl daemon-reload
systemctl enable --quiet chronicle-hub
systemctl restart chronicle-hub
healthy() { python3 -c 'import urllib.request; urllib.request.urlopen("http://127.0.0.1:18080/status", timeout=3)' 2>/dev/null; }
for _ in 1 2 3 4 5 6 7 8 9 10; do healthy && break; sleep 1; done
healthy || { journalctl -u chronicle-hub -n 20 --no-pager; die "the hub did not start; Caddy was not changed"; }
echo "running"

if [ -n "$SITE" ]; then
    say "Caddy"
    if grep -qF "$SITE" "$CADDYFILE"; then
        echo "$SITE is already there"
    else
        backup="$CADDYFILE.before-chronicle-hub.$(date +%Y%m%d-%H%M%S)"
        cp -p "$CADDYFILE" "$backup"
        cat >> "$CADDYFILE" <<EOF

$SITE {
	reverse_proxy 127.0.0.1:18080
}
EOF
        check="$(mktemp)"
        if ! caddy validate --adapter caddyfile --config "$CADDYFILE" >"$check" 2>&1 || ! systemctl reload caddy; then
            cp -p "$backup" "$CADDYFILE"
            systemctl reload caddy || true
            tail -5 "$check"; rm -f "$check"
            die "Caddy did not accept the new site; its old settings are back"
        fi
        rm -f "$check"
        echo "added $SITE; the old file is $backup"
    fi
    for _ in $(seq 1 30); do
        python3 -c 'import sys, urllib.request; urllib.request.urlopen(f"https://{sys.argv[1]}/status", timeout=5)' "$SITE" 2>/dev/null && { echo "https://$SITE answers"; ok=1; break; }
        sleep 2
    done
    [ -n "${ok:-}" ] || echo "https://$SITE does not answer yet: see journalctl -u caddy -n 30"
fi

say "Other services"
systemctl --failed --no-legend --plain | grep . || echo "none failed"
echo
echo "How many are online: curl -s http://127.0.0.1:18080/status"
