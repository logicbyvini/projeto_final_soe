# Changelog

## [4.2.0] — 2026-12-02

### Ajustado
- Configuração operacional alinhada ao ensaio diagonal: fechamento de 2.000 ms,
  sono profundo de 2.000 ms e confirmação de reabertura de 450 ms.
- Limiar EAR de fechamento em 78% da referência e abertura em 82%.
- Buzzer passivo como padrão operacional.
- Parâmetros faciais padrão: escala 0.65, vizinhos 3 e yaw 0.65.
- Serviço systemd recebe o endereço da VPS por `/etc/default/dms-monitor`,
  sem publicar IP privado no repositório.
- `make install-service` cria o arquivo local somente se ele não existir.

### Observado em ensaio prático informado pelo usuário
- O reconhecimento diagonal melhorou.
- Com `--ear-open-ratio 0.82` e `--open-ms 450`, o buzzer passou a parar após a
  reabertura dos olhos, com pequeno atraso.
- O resultado é observação de bancada, não certificação ou validação automotiva.

### Limitações
- LBF ainda precisa ser validado em diferentes rostos, iluminação e poses.
- Cliente TCP ainda não possui outbox persistente com ACK.
- Implantação final depende da configuração local da VPS.

## [4.1.0]
- Detecção facial frontal e de perfil.
- Histerese para reduzir alternância entre cascades.
- Seleção de olho para landmarks LBF.

## [4.0.0]
- Primeira integração de detecção frontal/perfil e serviço Azure no pacote.
