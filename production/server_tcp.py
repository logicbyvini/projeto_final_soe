#!/usr/bin/env python3
"""SOE production TCP receiver.

Protocol: one UTF-8 JSON object per line (newline-delimited JSON).
Legacy telemetry.c clients (without event_id) are accepted and persisted.
Clients that send event_id receive an ACK only after SQLite commit.
"""
from __future__ import annotations

import json
import logging
import os
import socketserver
from typing import Any

from soe_db import init_db, normalize_event, store_event

BIND_HOST = os.environ.get("SOE_BIND_HOST", "0.0.0.0")
PORT = int(os.environ.get("SOE_TCP_PORT", "5000"))
MAX_LINE = int(os.environ.get("SOE_MAX_LINE_BYTES", "65536"))

logging.basicConfig(
    level=os.environ.get("SOE_LOG_LEVEL", "INFO").upper(),
    format="%(asctime)s %(levelname)s %(message)s",
)


class SOEHandler(socketserver.BaseRequestHandler):
    def handle(self) -> None:
        peer_ip = self.client_address[0]
        logging.info("conexão recebida de %s:%s", peer_ip, self.client_address[1])
        buffer = bytearray()

        while True:
            try:
                chunk = self.request.recv(4096)
            except OSError as exc:
                logging.warning("erro de recepção de %s: %s", peer_ip, exc)
                break
            if not chunk:
                break

            buffer.extend(chunk)
            if len(buffer) > MAX_LINE and b"\n" not in buffer:
                logging.warning("linha excedeu %d bytes; encerrando %s", MAX_LINE, peer_ip)
                self._send_error("linha JSON excedeu o limite")
                break

            while b"\n" in buffer:
                raw_line, _, remainder = buffer.partition(b"\n")
                buffer = bytearray(remainder)
                if not raw_line.strip():
                    continue
                if len(raw_line) > MAX_LINE:
                    self._send_error("linha JSON excedeu o limite")
                    continue

                try:
                    payload: Any = json.loads(raw_line.decode("utf-8"))
                    event = normalize_event(payload, peer_ip)
                    inserted = store_event(event)
                    logging.info(
                        "evento %s dispositivo=%s tipo=%s duracao=%.2fs buzzer=%s%s",
                        "armazenado" if inserted else "duplicado",
                        event["device_id"],
                        event["event_type"],
                        event["duration_s"],
                        bool(event["buzzer"]),
                        "" if inserted else " (sem novo registro)",
                    )

                    # O cliente C atual não envia event_id nem lê ACK.
                    # Só clientes atualizados recebem confirmação de aplicação.
                    if event["has_client_id"]:
                        self._send_json({
                            "type": "ack",
                            "event_id": event["event_id"],
                            "stored": True,
                            "duplicate": not inserted,
                        })
                except (UnicodeDecodeError, json.JSONDecodeError, ValueError) as exc:
                    logging.warning("evento inválido de %s: %s", peer_ip, exc)
                    self._send_error(str(exc))
                except Exception:
                    logging.exception("falha ao processar evento de %s", peer_ip)
                    self._send_error("erro interno ao armazenar evento")

        logging.info("conexão encerrada de %s", peer_ip)

    def _send_json(self, payload: dict[str, Any]) -> None:
        data = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8") + b"\n"
        self.request.sendall(data)

    def _send_error(self, message: str) -> None:
        try:
            self._send_json({"type": "error", "message": message[:200]})
        except OSError:
            pass


class SOEServer(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True
    request_queue_size = 32


def main() -> None:
    init_db()
    with SOEServer((BIND_HOST, PORT), SOEHandler) as server:
        logging.info("SOE TCP ouvindo em %s:%d", BIND_HOST, PORT)
        logging.info("banco SQLite: %s", os.environ.get("SOE_DB_PATH", "events.db"))
        logging.info("dispositivos permitidos: %s", os.environ.get("SOE_ALLOWED_DEVICE_IDS", "DMS_001"))
        try:
            server.serve_forever(poll_interval=0.5)
        except KeyboardInterrupt:
            logging.info("encerrando servidor TCP")


if __name__ == "__main__":
    main()
