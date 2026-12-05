# Visao_SOE_v4.2 — instalação e operação

## Configuração operacional

- Câmera oblíqua, aproximadamente 45° e acima da altura dos olhos.
- LBF + EAR individual por olho.
- `--ear-close-ratio 0.78`.
- `--ear-open-ratio 0.82`.
- `--close-ms 2000`.
- `--deep-ms 2000`.
- `--open-ms 450`.
- Buzzer passivo, GPIO17.
- Raspberry envia eventos à VPS pelo IP privado Tailscale.

## 1. Dependências Raspberry

```bash
sudo apt update
sudo apt install -y build-essential pkg-config libopencv-dev \
  libopencv-contrib-dev opencv-data libgpiod-dev wget
```

Confira o módulo Face:
```bash
test -f /usr/include/opencv4/opencv2/face.hpp && echo "OpenCV Face presente" || echo "OpenCV Face ausente"
pkg-config --libs opencv4 | tr ' ' '\\n' | grep opencv_face
```

Baixe o modelo:
```bash
make models
ls -lh models/lbfmodel.yaml
```

## 2. Compilar e testar

```bash
make clean
make -B test
make PI=1
```

## 3. Testar conexão privada

```bash
sudo tailscale status
tailscale ping IP_TAILSCALE_DA_VPS
python3 -c 'import socket; s=socket.create_connection(("IP_TAILSCALE_DA_VPS",5000),5); print("CONEXAO VPS OK"); s.close()'
```

## 4. Teste manual da V4.2

Com o veículo parado, sente-se na posição natural de direção, mantenha os olhos
abertos durante a calibração e olhe para a via:

```bash
sudo ./dms \\
  --server IP_TAILSCALE_DA_VPS:5000 \\
  --id DMS_001 \\
  --log /home/pi/Visao_SOE_v4_2/dms_eventos.jsonl \\
  --buzzer passive \\
  --close-ms 2000 \\
  --deep-ms 2000 \\
  --open-ms 450 \\
  --face-scale 0.65 \\
  --face-neighbors 3 \\
  --profile-cascade /usr/share/opencv4/haarcascades/haarcascade_profileface.xml \\
  --method lbf \\
  --lbf-model /home/pi/Visao_SOE_v4_2/models/lbfmodel.yaml \\
  --yaw 0.65 \\
  --ear-close-ratio 0.78 \\
  --ear-open-ratio 0.82 \\
  --stats 5
```

Não use `--sim` no ensaio físico do buzzer.

## 5. Serviço automático

```bash
sudo make install-service
sudo nano /etc/default/dms-monitor
```

Defina o IP privado:
```bash
SOE_SERVER=IP_TAILSCALE_DA_VPS
```

Depois:
```bash
sudo systemctl daemon-reload
sudo systemctl enable --now dms-monitor.service
sudo systemctl status dms-monitor.service --no-pager
sudo journalctl -u dms-monitor.service -f
```

## 6. Servidor Azure

No PowerShell:
```powershell
ssh azureuser@IP_PUBLICO_DA_VPS
```

Na VPS:
```bash
sudo systemctl status soe-tcp.service soe-dashboard.service --no-pager
sudo journalctl -u soe-tcp.service -f
sudo tailscale status
```

O painel deve ser publicado somente no tailnet:
```bash
sudo tailscale serve --bg 8000
sudo tailscale serve status
```

Não exponha TCP 5000 nem HTTP 8000 à internet pública.

## 7. Diagnóstico da reabertura

A configuração `--ear-open-ratio 0.82` e `--open-ms 450` foi relatada como
melhor no ensaio prático: o buzzer para após a reabertura, com pequeno atraso.
Para medir esse atraso, registre o momento em que EAR ultrapassa o limiar e
o momento em que a FSM gera `MICROSONO_FIM`/o GPIO desliga.

Não reduza `--open-ms` ou o limiar de abertura sem repetir testes de piscadas
e ruído para verificar falsos desligamentos.
