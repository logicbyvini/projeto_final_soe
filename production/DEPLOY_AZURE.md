# Implantação do servidor SOE na Microsoft Azure

## Arquitetura

- VM Ubuntu 24.04 ARM64.
- Servidor TCP Python na porta 5000.
- SQLite em `/var/lib/soe/events.db`.
- Painel Flask/Waitress em `127.0.0.1:8000`.
- Tailscale para rede privada entre VPS, Raspberry e notebook.
- Tailscale Serve para HTTPS privado do painel.

## Segurança de rede

No Network Security Group da VM:

- TCP 22: permitir somente do IP público administrativo (`/32`), quando possível.
- Não abrir TCP 5000 publicamente.
- Não abrir TCP 8000 publicamente.
- Não abrir TCP 443 publicamente se o painel for acessado somente pelo Tailscale Serve.

A porta 5000 deve ser alcançável pela Raspberry somente pelo tailnet. Configure
UFW para aceitar a interface `tailscale0` e o IP Tailscale da Raspberry.

## Instalação

Na VM Ubuntu:
```bash
sudo apt update
sudo apt install -y python3 python3-venv python3-pip curl ufw sqlite3
```

Instale Tailscale e autorize a VM:
```bash
curl -fsSL https://tailscale.com/install.sh | sh
sudo tailscale up
tailscale ip -4
```

Transfira a pasta `production/` do repositório para a VM. Na pasta:
```bash
sudo ./install_server.sh
sudo /opt/soe/venv/bin/python /opt/soe/app/create_admin.py
sudo systemctl enable --now soe-dashboard.service
sudo systemctl status soe-tcp.service soe-dashboard.service --no-pager
```

## Painel privado

```bash
sudo tailscale serve --bg 8000
sudo tailscale serve status
```

O endereço `*.ts.net` exibido pelo Tailscale é privado ao tailnet. Não use
Tailscale Funnel para este projeto.

## Verificação

```bash
sudo journalctl -u soe-tcp.service -f
sudo sqlite3 /var/lib/soe/events.db '.tables'
sudo systemctl status soe-tcp.service soe-dashboard.service --no-pager
```

Não versione `/etc/soe/soe.env`, senha, hash de senha, banco SQLite ou tokens
Tailscale. Use `production/config/soe.env.example` apenas como modelo.
