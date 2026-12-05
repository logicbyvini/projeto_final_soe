# SOE — Sistema de Monitoramento de Sonolência do Motorista

Projeto embarcado para detectar fechamento prolongado dos olhos, acionar alerta
sonoro local e transmitir eventos para um servidor privado.

**Versão:** 4.2.0  
**Plataforma:** Raspberry Pi 3 Model B / Raspberry Pi OS  
**Linguagens:** C e C++  
**Visão computacional:** OpenCV (Haar e LBF/Facemark)  
**Telemetria:** TCP + JSON Lines  
**Servidor:** Python + SQLite + Flask/Waitress  
**Rede privada:** Tailscale

## Arquitetura

```text
SmartCam S600
    |
    v
Raspberry Pi 3 Model B
    |-- V4L2 / captura de quadros
    |-- OpenCV: detecção facial frontal e de perfil
    |-- LBF: landmarks faciais e EAR individual por olho
    |-- Máquina de estados de sonolência
    |-- GPIO17 + transistor BC547 + buzzer passivo
    |-- Log local JSON Lines
    |
    | TCP / JSON Lines pela rede Tailscale
    v
VPS Azure (Ubuntu)
    |-- Receptor TCP :5000
    |-- Validação e armazenamento SQLite
    |-- Painel Flask + Waitress :8000 (localhost)
    |
    v
Tailscale Serve / HTTPS privado
    |
    v
Notebook autorizado no tailnet
```

O processamento de vídeo e a decisão de alarme são executados na Raspberry Pi.
A VPS recebe eventos de telemetria; não recebe nem processa o vídeo.

## Configuração operacional V4.2

Os parâmetros abaixo refletem o último ensaio prático relatado com a câmera
instalada aproximadamente 45° na diagonal e acima da linha dos olhos.

| Parâmetro | Valor |
|---|---:|
| Resolução solicitada | 640 × 480 |
| Taxa solicitada | 30 FPS |
| Método ocular | LBF + EAR |
| Referência ocular | Calibração independente por olho |
| Limiar de fechamento | 0,78 × EAR de referência |
| Limiar de abertura | 0,82 × EAR de referência |
| Fechamento para microsono | 2.000 ms |
| Sono profundo | 2.000 ms |
| Confirmação de reabertura | 450 ms + 3 quadros |
| Detector facial | Haar frontal + frontal alternativo + perfil |
| Buzzer | Passivo |
| GPIO | BCM 17 (pino físico 11) |
| Identificação | `DMS_001` |

A confirmação de reabertura de 450 ms foi escolhida após ensaio prático porque
melhorou o desligamento do buzzer quando os olhos reabrem, mantendo confirmação
temporal contra oscilações de classificação. O atraso observado deve ser medido
novamente em testes controlados.

**Importante:** o LBF é um modelo clássico de landmarks e não foi treinado
especificamente para câmera elevada a 45°. O resultado depende de os pontos
oculares acompanharem corretamente as pálpebras. A calibração não corrige
landmarks incorretos ou olhos ocluídos.

## Estrutura

- `main.c`: inicialização, opções de execução e integração dos módulos.
- `vision_detector.cpp/.h`: detecção facial, landmarks, classificação ocular e EAR.
- `drowsiness.c/.h`: máquina de estados e temporização de alertas.
- `buzzer.c/.h`: padrões sonoros para buzzer ativo/passivo.
- `gpio_rpi.c/.h`: acesso ao GPIO da Raspberry Pi.
- `capture_v4l2.c/.h`: captura por V4L2.
- `frame_ring.c/.h`: buffer circular de quadros.
- `telemetry.c/.h`: registro local e transmissão TCP.
- `tests/`: testes automatizados da FSM e runtime.
- `production/`: servidor TCP, banco SQLite e painel web.
- `docs/`: validação, arquitetura e procedimentos.
- `dsm-monitor.service`: serviço systemd do DMS na Raspberry.

## Requisitos e compilação

Na Raspberry:

```bash
sudo apt update
sudo apt install -y build-essential pkg-config \
  libopencv-dev libopencv-contrib-dev opencv-data \
  libgpiod-dev wget
```

Confira o módulo OpenCV Face:

```bash
test -f /usr/include/opencv4/opencv2/face.hpp \
  && echo "OpenCV Face presente" \
  || echo "OpenCV Face ausente"
```

Baixe o modelo LBF:

```bash
make models
```

O arquivo `models/lbfmodel.yaml` é baixado localmente e não deve ser enviado
ao Git. Consulte `models/README.md`.

Compile e execute os testes:

```bash
make clean
make -B test
make PI=1
```

Os testes C da FSM e do runtime não exigem câmera nem OpenCV. A compilação
completa do DMS exige bibliotecas OpenCV compatíveis com a Raspberry Pi.

## Execução manual

Substitua `IP_TAILSCALE_DA_VPS` pelo endereço privado real da VPS:

```bash
sudo ./dms \
  --server IP_TAILSCALE_DA_VPS:5000 \
  --id DMS_001 \
  --log /home/pi/Visao_SOE_v4_2/dms_eventos.jsonl \
  --buzzer passive \
  --close-ms 2000 \
  --deep-ms 2000 \
  --open-ms 450 \
  --face-scale 0.65 \
  --face-neighbors 3 \
  --profile-cascade /usr/share/opencv4/haarcascades/haarcascade_profileface.xml \
  --method lbf \
  --lbf-model /home/pi/Visao_SOE_v4_2/models/lbfmodel.yaml \
  --yaw 0.65 \
  --ear-close-ratio 0.78 \
  --ear-open-ratio 0.82 \
  --stats 5
```

Não use `--sim` no ensaio físico do buzzer.

## Inicialização automática na Raspberry

```bash
sudo make install-service
sudo nano /etc/default/dms-monitor
```

Defina o IP Tailscale privado:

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

## Servidor de produção

Consulte [`production/README_PRODUCAO.md`](production/README_PRODUCAO.md)
e [`production/DEPLOY_AZURE.md`](production/DEPLOY_AZURE.md).

O servidor recebe uma mensagem JSON por linha via TCP, valida os campos e
armazena eventos no SQLite. O painel web é servido em `127.0.0.1:8000` e pode
ser publicado somente no tailnet usando Tailscale Serve.

Não exponha publicamente as portas TCP 5000 ou HTTP 8000.

## Testes e resultados

Consulte [`docs/VALIDACAO_V4_2.md`](docs/VALIDACAO_V4_2.md) para a matriz de
testes, resultados observados e limitações conhecidas.

Testes simulados, testes físicos na Raspberry e integração com a VPS devem ser
registrados separadamente. Testes automatizados não substituem a validação com
câmera e buzzer reais.

## Limitações conhecidas

- A precisão do LBF em câmera elevada/diagonal depende da visibilidade e da
  qualidade dos landmarks oculares.
- 30 FPS é a taxa solicitada; o desempenho real varia conforme Pi, câmera e carga.
- O cliente `telemetry.c` ainda mantém a fila em RAM, não envia `event_id` e
  não aguarda ACK. Entrega resiliente após reboot exige outbox persistente e ACK.
- O campo `buzzer` da telemetria representa o estado lógico solicitado; não
  substitui a validação elétrica do buzzer.
- O projeto é um protótipo acadêmico, não um dispositivo automotivo certificado
  nem substituto de medidas de segurança do veículo.

## Segurança e publicação

- Não versione senhas, tokens, chaves SSH, arquivos `.env`, bancos de dados,
  logs de eventos ou IPs privados do tailnet.
- Não inclua `lbfmodel.yaml` no Git; use `make models`.
- Não inclua o binário `dms` nem arquivos `.o`.
- O repositório ainda não declara uma licença de software. Defina uma licença
  antes de permitir reutilização ou distribuição por terceiros.
