# Validação V4.2 — testes automatizados e ensaio prático

**Data da consolidação:** 02/12/2026  
**Versão:** 4.2.0

## Configuração do ensaio diagonal

- Raspberry Pi 3 Model B.
- Câmera aproximadamente 45° na diagonal e acima da altura dos olhos.
- OpenCV LBF/68 landmarks e cálculo EAR.
- Buzzer passivo no GPIO17, acionado por BC547.
- Fechamento: 2.000 ms.
- Limiar EAR fechado: 0,78 × referência.
- Limiar EAR aberto: 0,82 × referência.
- Confirmação de reabertura: 450 ms e três quadros abertos.
- Telemetria TCP para VPS Azure por Tailscale.

## Resultados automatizados

| Teste | Escopo | Resultado |
|---|---|---|
| `tests/test_fsm` | FSM, piscadas, fechamento prolongado, reabertura e distração | Aprovado em ambiente de desenvolvimento |
| `tests/test_runtime` | Buzzer simulado, buffer circular e fila TCP em memória | Aprovado em ambiente de desenvolvimento |
| `production/tests/test_server.py` | Recepção TCP, validação, SQLite, deduplicação e ACK com `event_id` | Aprovado em ambiente de desenvolvimento |

Os testes automatizados não validam a câmera, os landmarks LBF ou o buzzer físico.

## Resultado prático informado pelo usuário

| Cenário | Observação relatada |
|---|---|
| Rosto frontal | Detecção facial e ocular funciona melhor |
| Rosto na diagonal | Reconhecimento melhorou em relação à versão anterior |
| Olhos fechados pelo tempo configurado | O buzzer é acionado |
| Reabertura dos olhos | O buzzer para após pequeno atraso com `--ear-open-ratio 0.82` e `--open-ms 450` |

Esse resultado é relato de ensaio prático, não medição independente. Para
transformar a observação em evidência quantitativa, registrar EAR com olhos
abertos/fechados, olho selecionado, FPS e tempo entre reabertura e desligamento.

## Procedimento recomendado de repetição

Com o veículo parado e a câmera na posição definitiva:

1. Manter os olhos abertos por 10 segundos após a calibração.
2. Realizar cinco piscadas naturais.
3. Fechar os olhos por aproximadamente 2 segundos.
4. Reabrir e manter os olhos abertos por pelo menos 5 segundos.
5. Repetir três vezes.
6. Registrar EAR, baseline, limiares, olho selecionado e estado da FSM.
7. Confirmar `MICROSONO_FIM` e o retorno do GPIO ao nível de silêncio.
8. Confirmar que o evento chegou ao servidor e aparece no painel.

Não realizar esses ensaios com o veículo em movimento. Não reduzir limiares
sem repetir testes de piscadas e ruído para verificar falsos positivos.

## Limitações e próximos passos

- LBF pode produzir landmarks incorretos em ângulos elevados, oclusão, óculos
  ou iluminação desfavorável.
- A confirmação de 450 ms introduz atraso intencional na desativação do alarme.
- A fila TCP do cliente embarcado ainda é volátil; uma queda de energia pode
  perder eventos ainda não enviados.
- O cliente C ainda não envia `event_id` nem espera ACK do servidor.
- Não declarar entrega garantida após reboot até implementar e testar outbox
  persistente e ACK.

A versão 4.2 deve ser descrita como protótipo funcional observado em bancada,
não como sistema automotivo certificado.
