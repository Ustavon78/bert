# SPDX-License-Identifier: GPL-3.0-or-later
"""Neues Display anlegen:  python add_device.py RAUM ["NAME"]

Beispiel:  python add_device.py 118 "Raum 118 Eingang"
Gibt ID und Token einmalig aus. Das Token wird nur als Hash gespeichert.
"""

import hashlib
import secrets
import sys
from datetime import datetime

from sqlalchemy import insert, select, update

from db import devices, engine


def create_device(room: str, name: str | None = None) -> tuple[str, str, str]:
    """Legt ein Display an und gibt (ID, Token, Setup-Code) zurück."""
    token = secrets.token_urlsafe(32)
    setup_code = secrets.token_hex(4)  # 8 characters, WLAN password of the setup access point
    with engine.begin() as conn:
        existing = set(conn.execute(select(devices.c.id)).scalars())
        while True:
            device_id = str(secrets.randbelow(900000) + 100000)
            if device_id not in existing:
                break
        conn.execute(insert(devices).values(
            id=device_id, name=name or f"Raum {room}", room=room,
            token_hash=hashlib.sha256(token.encode()).hexdigest(),
            setup_code=setup_code,
            mode="active", ota_force=False, created_at=datetime.now(),
        ))
    return device_id, token, setup_code


def rotate_token(device_id: str) -> str | None:
    """Give a device a new token (the old one stops working). Returns the new token or None."""
    token = secrets.token_urlsafe(32)
    with engine.begin() as conn:
        result = conn.execute(update(devices).where(devices.c.id == device_id).values(
            token_hash=hashlib.sha256(token.encode()).hexdigest()))
    return token if result.rowcount else None


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit('Aufruf: python add_device.py RAUM ["NAME"]')
    new_id, new_token, new_code = create_device(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
    print(f"ID:         {new_id}")
    print(f"Token:      {new_token}")
    print(f"Setup code: {new_code}")
    print("Token und Setup-Code werden nur jetzt angezeigt. Bitte sicher aufs Display übertragen.")