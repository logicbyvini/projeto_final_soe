#!/usr/bin/env bash
set -euo pipefail

if [[ "${EUID}" -ne 0 ]]; then
  echo "Execute como root: sudo ./install_server.sh"
  exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if ! id soe >/dev/null 2>&1; then
  useradd --system --home-dir /var/lib/soe --create-home --shell /usr/sbin/nologin soe
fi

install -d -o root -g root -m 0755 /opt/soe/app
install -d -o soe -g soe -m 0750 /var/lib/soe
install -d -o root -g root -m 0755 /etc/soe

install -m 0644 "$SCRIPT_DIR/soe_db.py" /opt/soe/app/soe_db.py
install -m 0644 "$SCRIPT_DIR/server_tcp.py" /opt/soe/app/server_tcp.py
install -m 0644 "$SCRIPT_DIR/dashboard.py" /opt/soe/app/dashboard.py
install -m 0644 "$SCRIPT_DIR/create_admin.py" /opt/soe/app/create_admin.py
install -m 0644 "$SCRIPT_DIR/requirements.txt" /opt/soe/app/requirements.txt
install -d -m 0755 /opt/soe/app/templates /opt/soe/app/static
cp -a "$SCRIPT_DIR/templates/." /opt/soe/app/templates/
cp -a "$SCRIPT_DIR/static/." /opt/soe/app/static/
chown -R root:root /opt/soe/app

python3 -m venv /opt/soe/venv
/opt/soe/venv/bin/pip install --upgrade pip
/opt/soe/venv/bin/pip install -r /opt/soe/app/requirements.txt

if [[ ! -f /etc/soe/soe.env ]]; then
  install -m 0600 "$SCRIPT_DIR/config/soe.env.example" /etc/soe/soe.env
fi

install -m 0644 "$SCRIPT_DIR/systemd/soe-tcp.service" /etc/systemd/system/soe-tcp.service
install -m 0644 "$SCRIPT_DIR/systemd/soe-dashboard.service" /etc/systemd/system/soe-dashboard.service

systemctl daemon-reload
systemctl enable --now soe-tcp.service

echo
echo "Servidor TCP instalado e habilitado."
echo "Próximos passos:"
echo "  1) sudo /opt/soe/venv/bin/python /opt/soe/app/create_admin.py"
echo "  2) sudo systemctl enable --now soe-dashboard.service"
echo "  3) sudo tailscale serve --bg 8000"
echo "  4) sudo tailscale serve status"
