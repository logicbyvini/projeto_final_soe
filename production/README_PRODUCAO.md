# SOE — servidor de telemetria e painel de produção

Este diretório contém o servidor que recebe os eventos enviados pela Raspberry
Pi e apresenta um painel privado.

## Componentes

- `server_tcp.py`: receptor TCP newline-delimited JSON, porta 5000.
- `soe_db.py`: validação e persistência SQLite.
- `dashboard.py`: painel Flask protegido por senha.
- `create_admin.py`: cria hash de senha e chave de sessão em `/etc/soe/soe.env`.
- `systemd/`: serviços TCP e painel.
- `install_server.sh`: instalação em `/opt/soe`.
- `templates/` e `static/`: interface do painel.

## Implantação na Azure

Consulte [`DEPLOY_AZURE.md`](DEPLOY_AZURE.md). O servidor foi preparado para
Ubuntu 24.04 ARM64 e deve ser acessado pela rede privada Tailscale.

## Instalar

```bash
sudo apt update
sudo apt install -y python3 python3-venv python3-pip
sudo ./install_server.sh
sudo /opt/soe/venv/bin/python /opt/soe/app/create_admin.py
sudo systemctl enable --now soe-dashboard.service
sudo systemctl status soe-tcp.service soe-dashboard.service --no-pager
```

O instalador cria `/etc/soe/soe.env` a partir do exemplo se ainda não existir.
O script `create_admin.py` solicita a senha e grava seu hash. Não versione esse
arquivo de configuração real.

## Tailscale e painel

Instale Tailscale na VPS, Raspberry e notebook, autorize os dispositivos no
mesmo tailnet e anote o IP Tailscale de cada equipamento.

O receptor TCP deve ficar acessível somente pela interface privada Tailscale.
O painel Waitress escuta em `127.0.0.1:8000`; publique-o com:

```bash
sudo tailscale serve --bg 8000
sudo tailscale serve status
```

Não use Funnel e não exponha as portas 5000 ou 8000 publicamente.

## Compatibilidade e confiabilidade

O `telemetry.c` atual envia uma linha JSON terminada em `\n` por TCP, não
envia `event_id` e não lê ACK. O servidor aceita esse protocolo legado e grava
os eventos recebidos no SQLite. O servidor responde ACK quando o cliente envia
`event_id`, mas o cliente C atual ainda não implementa esse fluxo.

A fila do cliente C é volátil (RAM). Portanto, ainda não há garantia de entrega
após reinicialização da Raspberry ou queda de energia. A próxima evolução deve
implementar outbox persistente, `event_id`, leitura de ACK e reenvio após
reconexão.

O campo `buzzer=true` representa o estado lógico solicitado pelo DMS; não
substitui a validação elétrica do buzzer.
