# Próxima atualização necessária no cliente Raspberry

O servidor de produção aceita o formato JSONL atual e persiste os eventos. Para
entrega resiliente, a próxima versão do cliente C deve implementar:

1. `event_id` único por evento (persistido para sobreviver a reboot).
2. Leitura da resposta ACK do servidor, com timeout e validação do ID.
3. Remoção do evento da outbox somente após ACK correspondente.
4. Outbox persistente em disco, com escrita atômica/append + fsync.
5. Reenvio após reconexão e deduplicação no servidor.
6. Teste de queda de internet, queda de processo e reinicialização da Pi.

O servidor já reconhece `event_id` e devolve ACK após o commit SQLite. O
`telemetry.c` enviado no pacote original não lê ACK e não envia `event_id`.
Não considerar o sistema à prova de perda até esta etapa ser concluída.
