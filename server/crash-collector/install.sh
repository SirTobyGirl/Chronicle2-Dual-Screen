#!/usr/bin/env bash
# Installs or updates the crash collector as a systemd service, and can give it an address in Caddy.
#
#   sudo ./install.sh                          the service only, on 127.0.0.1
#   sudo ./install.sh --caddy reports.example  also adds that site to /etc/caddy/Caddyfile and reloads Caddy
#
# Run it again to update. It keeps the password and the reports, backs the Caddyfile up before changing it, and puts it
# back if Caddy does not accept the result. No other service is stopped or restarted.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SITE=""
CADDYFILE=/etc/caddy/Caddyfile
ENV_FILE=/etc/crash-collector.env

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
if ! systemctl is-active --quiet crash-collector; then
    for port in 18070 18071; do
        [ -z "$(ss -Hltn "sport = :$port")" ] || die "port $port is in use by something else"
    done
fi
if [ -n "$SITE" ]; then
    command -v caddy >/dev/null && [ -f "$CADDYFILE" ] || die "Caddy or $CADDYFILE is missing"
    getent ahosts "$SITE" >/dev/null || die "$SITE does not resolve"
fi
echo ok

say "Service"
install -d -m 755 /opt/crash-collector
install -m 644 "$HERE/collector.py" /opt/crash-collector/collector.py
install -m 644 "$HERE/crash-collector.service" /etc/systemd/system/crash-collector.service
if [ ! -f "$ENV_FILE" ]; then
    (umask 077; printf 'CRASH_ADMIN_PASSWORD=%s\nCRASH_TRUST_PROXY=1\n' "$(python3 -c 'import secrets; print(secrets.token_urlsafe(18))')" > "$ENV_FILE")
fi
systemctl daemon-reload
systemctl enable --quiet crash-collector
systemctl restart crash-collector
healthy() { python3 -c 'import urllib.request; urllib.request.urlopen("http://127.0.0.1:18070/health", timeout=3)' 2>/dev/null; }
for _ in 1 2 3 4 5 6 7 8 9 10; do healthy && break; sleep 1; done
healthy || { journalctl -u crash-collector -n 20 --no-pager; die "the collector did not start; Caddy was not changed"; }
echo "running"

if [ -n "$SITE" ]; then
    say "Caddy"
    if grep -qF "$SITE" "$CADDYFILE"; then
        echo "$SITE is already there"
    else
        backup="$CADDYFILE.before-crash-collector.$(date +%Y%m%d-%H%M%S)"
        cp -p "$CADDYFILE" "$backup"
        cat >> "$CADDYFILE" <<EOF

$SITE {
	request_body {
		max_size 5MB
	}
	reverse_proxy 127.0.0.1:18070
}
EOF
        if ! caddy validate --adapter caddyfile --config "$CADDYFILE" >/tmp/caddy-validate.$$ 2>&1 || ! systemctl reload caddy; then
            cp -p "$backup" "$CADDYFILE"
            systemctl reload caddy || true
            tail -5 /tmp/caddy-validate.$$; rm -f /tmp/caddy-validate.$$
            die "Caddy did not accept the new site; its old settings are back"
        fi
        rm -f /tmp/caddy-validate.$$
        echo "added $SITE; the old file is $backup"
    fi
    for _ in $(seq 1 30); do
        python3 -c 'import sys, urllib.request; urllib.request.urlopen(f"https://{sys.argv[1]}/health", timeout=5)' "$SITE" 2>/dev/null && { echo "https://$SITE answers"; ok=1; break; }
        sleep 2
    done
    [ -n "${ok:-}" ] || echo "https://$SITE does not answer yet: see journalctl -u caddy -n 30"
fi

say "Other services"
systemctl --failed --no-legend --plain | grep . || echo "none failed"
echo
echo "The list's password is in $ENV_FILE. To see the list: ssh -L 18071:127.0.0.1:18071 SERVER, then http://127.0.0.1:18071"
