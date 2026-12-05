"""SQLite persistence layer for the SOE production telemetry server."""
from __future__ import annotations

import hashlib
import json
import math
import os
import sqlite3
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

EVENT_TYPES = {
    "MICROSONO",
    "SONO_PROFUNDO",
    "MICROSONO_FIM",
    "DISTRACAO",
    "DISTRACAO_FIM",
}


def database_path() -> str:
    return os.environ.get(
        "SOE_DB_PATH",
        str(Path(__file__).resolve().parent / "events.db"),
    )


def connect_db() -> sqlite3.Connection:
    path = Path(database_path())
    path.parent.mkdir(parents=True, exist_ok=True)
    conn = sqlite3.connect(str(path), timeout=10)
    conn.row_factory = sqlite3.Row
    conn.execute("PRAGMA foreign_keys = ON")
    conn.execute("PRAGMA busy_timeout = 10000")
    return conn


def init_db() -> None:
    with connect_db() as conn:
        conn.execute("PRAGMA journal_mode = WAL")
        conn.execute("PRAGMA synchronous = FULL")
        conn.executescript(
            """
            CREATE TABLE IF NOT EXISTS events (
                event_id       TEXT PRIMARY KEY,
                device_id      TEXT NOT NULL,
                event_type     TEXT NOT NULL,
                event_timestamp TEXT NOT NULL,
                received_at    TEXT NOT NULL,
                duration_s     REAL NOT NULL,
                occurrences    INTEGER NOT NULL,
                ear            REAL,
                buzzer         INTEGER NOT NULL,
                method         TEXT NOT NULL,
                source_ip      TEXT NOT NULL,
                raw_json       TEXT NOT NULL
            );

            CREATE INDEX IF NOT EXISTS idx_events_received
                ON events(received_at DESC);
            CREATE INDEX IF NOT EXISTS idx_events_device
                ON events(device_id, received_at DESC);
            CREATE INDEX IF NOT EXISTS idx_events_type
                ON events(event_type, received_at DESC);
            """
        )


def _as_finite_float(value: Any, field: str, minimum: float, maximum: float) -> float:
    try:
        result = float(value)
    except (TypeError, ValueError):
        raise ValueError(f"campo '{field}' precisa ser numérico")
    if not math.isfinite(result) or result < minimum or result > maximum:
        raise ValueError(f"campo '{field}' fora do intervalo permitido")
    return result


def normalize_event(payload: Any, source_ip: str) -> dict[str, Any]:
    if not isinstance(payload, dict):
        raise ValueError("o JSON precisa ser um objeto")

    device_id = payload.get("dispositivo", payload.get("device_id"))
    event_type = payload.get("evento", payload.get("event"))
    timestamp = payload.get("timestamp")

    if not isinstance(device_id, str) or not device_id or len(device_id) > 32:
        raise ValueError("dispositivo ausente ou inválido")
    if not isinstance(event_type, str) or event_type not in EVENT_TYPES:
        raise ValueError("tipo de evento não permitido")
    if not isinstance(timestamp, str) or not timestamp or len(timestamp) > 64:
        raise ValueError("timestamp ausente ou inválido")

    # Aceita timestamps ISO-8601 com offset, como os enviados pelo DMS.
    try:
        datetime.fromisoformat(timestamp.replace("Z", "+00:00"))
    except ValueError:
        raise ValueError("timestamp não está em formato ISO-8601")

    duration = _as_finite_float(payload.get("duracao", 0), "duracao", 0, 86400)
    try:
        occurrences = int(payload.get("ocorrencias", 0))
    except (TypeError, ValueError):
        raise ValueError("ocorrencias precisa ser inteiro")
    if occurrences < 0 or occurrences > 2_000_000_000:
        raise ValueError("ocorrencias fora do intervalo permitido")

    ear_value = payload.get("ear")
    ear = None if ear_value is None else _as_finite_float(ear_value, "ear", -1, 10)

    buzzer_value = payload.get("buzzer", False)
    if isinstance(buzzer_value, bool):
        buzzer = int(buzzer_value)
    elif buzzer_value in (0, 1):
        buzzer = int(buzzer_value)
    else:
        raise ValueError("buzzer precisa ser booleano")

    method = payload.get("metodo", "desconhecido")
    if not isinstance(method, str) or len(method) > 16:
        raise ValueError("metodo inválido")

    canonical = json.dumps(payload, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    supplied_id = payload.get("event_id")
    if supplied_id is not None:
        if not isinstance(supplied_id, str) or not supplied_id or len(supplied_id) > 128:
            raise ValueError("event_id inválido")
        event_id = supplied_id
        has_client_id = True
    else:
        # Compatibilidade com o telemetry.c atual (sem ACK/event_id).
        # Reenvios idênticos da mesma linha JSON são deduplicados.
        event_id = "legacy-" + hashlib.sha256(canonical.encode("utf-8")).hexdigest()
        has_client_id = False

    allowed = {
        item.strip()
        for item in os.environ.get("SOE_ALLOWED_DEVICE_IDS", "DMS_001").split(",")
        if item.strip()
    }
    if allowed and device_id not in allowed:
        raise ValueError("dispositivo não autorizado")

    return {
        "event_id": event_id,
        "has_client_id": has_client_id,
        "device_id": device_id,
        "event_type": event_type,
        "event_timestamp": timestamp,
        "received_at": datetime.now(timezone.utc).isoformat(timespec="milliseconds"),
        "duration_s": duration,
        "occurrences": occurrences,
        "ear": ear,
        "buzzer": buzzer,
        "method": method,
        "source_ip": source_ip,
        "raw_json": canonical,
    }


def store_event(event: dict[str, Any]) -> bool:
    """Return True when inserted; False when this event_id already exists."""
    with connect_db() as conn:
        cursor = conn.execute(
            """
            INSERT OR IGNORE INTO events (
                event_id, device_id, event_type, event_timestamp, received_at,
                duration_s, occurrences, ear, buzzer, method, source_ip, raw_json
            ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
            """,
            (
                event["event_id"],
                event["device_id"],
                event["event_type"],
                event["event_timestamp"],
                event["received_at"],
                event["duration_s"],
                event["occurrences"],
                event["ear"],
                event["buzzer"],
                event["method"],
                event["source_ip"],
                event["raw_json"],
            ),
        )
        return cursor.rowcount == 1


def get_summary() -> dict[str, Any]:
    init_db()
    with connect_db() as conn:
        row = conn.execute(
            """
            SELECT
                COUNT(*) AS total,
                SUM(CASE WHEN event_type='MICROSONO' THEN 1 ELSE 0 END) AS microsleeps,
                SUM(CASE WHEN event_type='SONO_PROFUNDO' THEN 1 ELSE 0 END) AS deep_sleeps,
                SUM(CASE WHEN event_type='DISTRACAO' THEN 1 ELSE 0 END) AS distractions,
                MAX(received_at) AS last_received
            FROM events
            """
        ).fetchone()
        return dict(row)


def get_recent_events(limit: int = 100) -> list[dict[str, Any]]:
    init_db()
    limit = max(1, min(int(limit), 500))
    with connect_db() as conn:
        rows = conn.execute(
            "SELECT * FROM events ORDER BY received_at DESC LIMIT ?", (limit,)
        ).fetchall()
        return [dict(row) for row in rows]


def get_daily_counts(days: int = 7) -> list[dict[str, Any]]:
    init_db()
    days = max(1, min(int(days), 30))
    with connect_db() as conn:
        rows = conn.execute(
            """
            SELECT date(received_at) AS day, COUNT(*) AS total
            FROM events
            WHERE datetime(received_at) >= datetime('now', ?)
            GROUP BY date(received_at)
            ORDER BY day ASC
            """,
            (f"-{days - 1} days",),
        ).fetchall()
        return [dict(row) for row in rows]
