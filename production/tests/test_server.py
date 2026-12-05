import json
import os
import socket
import tempfile
import threading
import time
import unittest
from pathlib import Path

TMP = tempfile.TemporaryDirectory()
os.environ["SOE_DB_PATH"] = str(Path(TMP.name) / "test.db")
os.environ["SOE_ALLOWED_DEVICE_IDS"] = "DMS_001"

from soe_db import connect_db, init_db, normalize_event, store_event, get_summary, get_recent_events
from server_tcp import SOEHandler, SOEServer


class ProductionServerTests(unittest.TestCase):
    def setUp(self):
        init_db()
        with connect_db() as conn:
            conn.execute("DELETE FROM events")

    def sample(self):
        return {
            "dispositivo": "DMS_001",
            "evento": "MICROSONO",
            "timestamp": "2026-11-27T12:00:00.000-03:00",
            "duracao": 2.1,
            "ocorrencias": 1,
            "ear": None,
            "buzzer": True,
            "metodo": "haar",
        }

    def test_store_legacy_event_and_deduplicate(self):
        payload = self.sample()
        event1 = normalize_event(payload, "100.64.0.2")
        event2 = normalize_event(payload, "100.64.0.2")
        self.assertFalse(event1["has_client_id"])
        self.assertTrue(store_event(event1))
        self.assertFalse(store_event(event2))
        self.assertEqual(get_summary()["total"], 1)
        self.assertEqual(get_summary()["microsleeps"], 1)

    def test_store_event_with_client_id(self):
        payload = self.sample()
        payload["event_id"] = "DMS_001-boot-0001"
        event = normalize_event(payload, "100.64.0.2")
        self.assertTrue(event["has_client_id"])
        self.assertTrue(store_event(event))
        self.assertEqual(get_recent_events(1)[0]["event_id"], "DMS_001-boot-0001")

    def test_reject_unknown_device(self):
        payload = self.sample()
        payload["dispositivo"] = "OUTRO"
        with self.assertRaises(ValueError):
            normalize_event(payload, "100.64.0.2")

    def test_tcp_legacy_and_ack_protocol(self):
        init_db()
        server = SOEServer(("127.0.0.1", 0), SOEHandler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        port = server.server_address[1]
        try:
            # Legacy client: newline JSON is stored, no ACK is sent.
            with socket.create_connection(("127.0.0.1", port), timeout=2) as client:
                client.sendall(json.dumps(self.sample()).encode() + b"\n")
                client.shutdown(socket.SHUT_WR)
            for _ in range(100):
                if get_summary()["total"] == 1:
                    break
                time.sleep(0.02)
            self.assertEqual(get_summary()["total"], 1)

            # Updated client: event_id gets an ACK only after SQLite insert.
            payload = self.sample()
            payload["event_id"] = "DMS_001-boot-0002"
            with socket.create_connection(("127.0.0.1", port), timeout=2) as client:
                client.sendall(json.dumps(payload).encode() + b"\n")
                response = b""
                while not response.endswith(b"\n"):
                    part = client.recv(1024)
                    if not part:
                        break
                    response += part
            ack = json.loads(response.decode())
            self.assertEqual(ack["type"], "ack")
            self.assertEqual(ack["event_id"], "DMS_001-boot-0002")
            self.assertTrue(ack["stored"])
            self.assertEqual(get_summary()["total"], 2)
        finally:
            server.shutdown()
            server.server_close()
            thread.join(timeout=2)


if __name__ == "__main__":
    unittest.main(verbosity=2)
