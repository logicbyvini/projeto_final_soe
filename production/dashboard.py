#!/usr/bin/env python3
"""Private SOE dashboard. Run behind Tailscale Serve, not on a public interface."""
from __future__ import annotations

import hmac
import os
import secrets
from datetime import timedelta

from flask import Flask, abort, jsonify, redirect, render_template, request, session, url_for
from werkzeug.security import check_password_hash

from soe_db import get_daily_counts, get_recent_events, get_summary, init_db

PASSWORD_HASH = os.environ.get("SOE_DASHBOARD_PASSWORD_HASH", "")
SECRET_KEY = os.environ.get("SOE_SECRET_KEY", "")

if not PASSWORD_HASH or PASSWORD_HASH == "CHANGE_ME":
    raise RuntimeError("Configure SOE_DASHBOARD_PASSWORD_HASH com create_admin.py")
if not SECRET_KEY or SECRET_KEY == "CHANGE_ME":
    raise RuntimeError("Configure SOE_SECRET_KEY com create_admin.py")

app = Flask(__name__)
app.secret_key = SECRET_KEY
app.config.update(
    SESSION_COOKIE_HTTPONLY=True,
    SESSION_COOKIE_SECURE=os.environ.get("SOE_COOKIE_SECURE", "true").lower() == "true",
    SESSION_COOKIE_SAMESITE="Strict",
    PERMANENT_SESSION_LIFETIME=timedelta(hours=8),
)


@app.before_request
def require_login():
    if request.endpoint in {"login", "healthz", "static"}:
        return None
    if not session.get("authenticated"):
        return redirect(url_for("login", next=request.path))
    return None


def csrf_token() -> str:
    token = session.get("csrf_token")
    if not token:
        token = secrets.token_urlsafe(32)
        session["csrf_token"] = token
    return token


def check_csrf() -> None:
    submitted = request.form.get("csrf_token", "")
    expected = session.get("csrf_token", "")
    if not expected or not hmac.compare_digest(submitted, expected):
        abort(400, "Token CSRF inválido")


@app.get("/healthz")
def healthz():
    return jsonify(status="ok", service="soe-dashboard")


@app.route("/login", methods=["GET", "POST"])
def login():
    error = None
    if request.method == "POST":
        check_csrf()
        password = request.form.get("password", "")
        if check_password_hash(PASSWORD_HASH, password):
            session.clear()
            session["authenticated"] = True
            session.permanent = True
            session["csrf_token"] = secrets.token_urlsafe(32)
            target = request.args.get("next", "")
            if not target.startswith("/") or target.startswith("//"):
                target = url_for("index")
            return redirect(target)
        error = "Senha incorreta."
    return render_template("login.html", csrf_token=csrf_token(), error=error)


@app.post("/logout")
def logout():
    check_csrf()
    session.clear()
    return redirect(url_for("login"))


@app.get("/")
def index():
    init_db()
    summary = get_summary()
    events = get_recent_events(100)
    daily = get_daily_counts(7)
    max_count = max([item["total"] for item in daily], default=1)
    for item in daily:
        item["bar_width"] = max(3, int(item["total"] / max_count * 100))
    return render_template(
        "index.html",
        summary=summary,
        events=events,
        daily=daily,
        csrf_token=csrf_token(),
    )


@app.get("/api/events")
def api_events():
    limit = request.args.get("limit", "100")
    try:
        limit = int(limit)
    except ValueError:
        abort(400, "limit inválido")
    return jsonify(get_recent_events(limit))


if __name__ == "__main__":
    raise SystemExit("Execute com waitress-serve; não use o servidor Flask de desenvolvimento.")
