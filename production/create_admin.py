#!/usr/bin/env python3
"""Create/update the private dashboard credentials in /etc/soe/soe.env."""
from __future__ import annotations

import getpass
import os
import secrets
import tempfile
from pathlib import Path

from werkzeug.security import generate_password_hash

ENV_PATH = Path("/etc/soe/soe.env")


def main() -> None:
    if os.geteuid() != 0:
        raise SystemExit("Execute com sudo: sudo /opt/soe/venv/bin/python /opt/soe/app/create_admin.py")

    first = getpass.getpass("Defina uma senha para o painel (mínimo 12 caracteres): ")
    second = getpass.getpass("Repita a senha: ")
    if len(first) < 12:
        raise SystemExit("A senha precisa ter pelo menos 12 caracteres.")
    if first != second:
        raise SystemExit("As senhas não conferem.")

    existing = {}
    if ENV_PATH.exists():
        for line in ENV_PATH.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            key, value = line.split("=", 1)
            existing[key] = value

    existing.setdefault("SOE_BIND_HOST", "0.0.0.0")
    existing.setdefault("SOE_TCP_PORT", "5000")
    existing.setdefault("SOE_DB_PATH", "/var/lib/soe/events.db")
    existing.setdefault("SOE_ALLOWED_DEVICE_IDS", "DMS_001")
    existing["SOE_SECRET_KEY"] = secrets.token_urlsafe(48)
    existing["SOE_DASHBOARD_PASSWORD_HASH"] = generate_password_hash(first)
    existing["SOE_COOKIE_SECURE"] = "true"

    ENV_PATH.parent.mkdir(parents=True, exist_ok=True)
    content = "\n".join(f"{key}={value}" for key, value in existing.items()) + "\n"
    fd, tmp_name = tempfile.mkstemp(prefix="soe.env.", dir=str(ENV_PATH.parent))
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as handle:
            handle.write(content)
            handle.flush()
            os.fsync(handle.fileno())
        os.chmod(tmp_name, 0o600)
        os.replace(tmp_name, ENV_PATH)
    finally:
        if os.path.exists(tmp_name):
            os.unlink(tmp_name)

    print("Credenciais do painel gravadas em /etc/soe/soe.env.")
    print("A senha em texto puro não foi armazenada.")


if __name__ == "__main__":
    main()
