# SPDX-License-Identifier: GPL-3.0-or-later
"""Event log for the admin page.

One row per event: admin action, login, setup mode, firmware change, device error.
The log is shown under "Protokoll" on the admin page. Old rows are deleted
automatically after EVENT_RETENTION_DAYS (default 30).

Writing an event must never break the actual request. Database errors are only
logged. Events never contain passwords, tokens or keys.
"""

import logging
import os
import re
import time
from datetime import datetime, timedelta

from sqlalchemy import delete, insert, select

from db import engine, events

log = logging.getLogger("uvicorn.error")

RETENTION_DAYS = int(os.getenv("EVENT_RETENTION_DAYS", "30"))
MAX_MESSAGE = 500
_control = re.compile(r"[\x00-\x1f\x7f]+")
_cleanup_at: float | None = None


def clean_text(value, limit: int = MAX_MESSAGE) -> str:
    """One line, no control characters, limited length (also used for device errors)."""
    text = _control.sub(" ", str(value if value is not None else ""))
    return " ".join(text.split())[:limit]


def record_event(kind: str, message: str, level: str = "info", device_id: str | None = None,
                 user: str | None = None, conn=None) -> None:
    """Write one event. Uses the given transaction or a short one of its own."""
    values = {
        "at": datetime.now(),
        "level": level if level in ("info", "warning", "error") else "info",
        "kind": clean_text(kind, 30) or "system",
        "device_id": clean_text(device_id, 12) or None,
        "user": clean_text(user, 40) or None,
        "message": clean_text(message) or "-",
    }
    try:
        if conn is not None:
            conn.execute(insert(events).values(**values))
        else:
            with engine.begin() as own:
                own.execute(insert(events).values(**values))
            cleanup()  # at most once per hour, also when nobody opens the log page
    except Exception as error:  # the log must not break the request
        log.warning("Could not write event %r: %s", values["message"], error)


def cleanup() -> None:
    """Delete rows older than RETENTION_DAYS. At most once per hour."""
    global _cleanup_at
    now = time.monotonic()
    if _cleanup_at is not None and now - _cleanup_at < 3600:
        return
    _cleanup_at = now
    cutoff = datetime.now() - timedelta(days=RETENTION_DAYS)
    try:
        with engine.begin() as conn:
            conn.execute(delete(events).where(events.c.at < cutoff))
    except Exception as error:
        log.warning("Could not clean up the event log: %s", error)


def recent(limit: int = 100, before_id: int | None = None, kind: str | None = None,
           device_id: str | None = None, level: str | None = None) -> list[dict]:
    """Newest events first. before_id is used for "load older entries"."""
    cleanup()
    query = select(events).order_by(events.c.id.desc()).limit(max(1, min(limit, 500)))
    if before_id:
        query = query.where(events.c.id < before_id)
    if kind:
        query = query.where(events.c.kind == kind)
    if device_id:
        query = query.where(events.c.device_id == device_id)
    if level:
        query = query.where(events.c.level == level)
    with engine.connect() as conn:
        rows = conn.execute(query).all()
    return [{
        "id": row.id, "at": row.at, "level": row.level, "kind": row.kind,
        "device_id": row.device_id, "user": row.user, "message": row.message,
    } for row in rows]

