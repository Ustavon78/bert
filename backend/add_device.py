# SPDX-License-Identifier: GPL-3.0-or-later
"""Neues Display anlegen:  python add_device.py RAUM ["NAME"]

Beispiel:  python add_device.py 118 "Raum 118 Eingang"

Das Gerät startet im Zustand `pending`. Erst wenn es sich mit dem Code vom Etikett meldet und
ein Admin es im Panel bestätigt, wird es `active`. Das Token erzeugt der Server bei der
Anmeldung; es wird nur als Hash gespeichert.
"""

import hashlib
import secrets
import sys
from datetime import datetime

from sqlalchemy import insert, select, update

from db import STATE_PENDING, devices, engine


def create_device(room: str, name: str | None = None) -> dict:
    """Legt ein Display an und gibt die Daten für das Etikett zurück."""
    setup_code = secrets.token_hex(4)            # 8 characters, WLAN password of the setup WLAN
    enroll_code = secrets.token_hex(4).upper()   # 8 characters, code on the label (valid until confirm)
    pair_code = str(secrets.randbelow(900000) + 100000)  # shown in the panel for the confirmation
    with engine.begin() as conn:
        existing = set(conn.execute(select(devices.c.id)).scalars())
        while True:
            device_id = str(secrets.randbelow(900000) + 100000)
            if device_id not in existing:
                break
        conn.execute(insert(devices).values(
            id=device_id, name=name or f"Raum {room}", room=room,
            # No usable token until the device enrolls: nobody can guess it, and no plaintext
            # token has to be stored on the server.
            token_hash=hashlib.sha256(secrets.token_bytes(32)).hexdigest(),
            state=STATE_PENDING, enroll_code=enroll_code, pair_code=pair_code,
            setup_code=setup_code,
            mode="active", ota_force=False, created_at=datetime.now(),
        ))
    return {"id": device_id, "setup_code": setup_code, "enroll_code": enroll_code,
            "pair_code": pair_code}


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
    created = create_device(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
    print(f"ID:          {created['id']}")
    print(f"Etikett:     {created['enroll_code']}  (steht im QR-Code, gilt bis zur Bestätigung)")
    print(f"Bestätigen:  {created['pair_code']}  (zeigt das Panel an)")
    print(f"Setup-WLAN:  Bert, Passwort {created['setup_code']}")
    print("Das Etikett mit dem QR-Code druckt das Panel: Geräte -> Etikett.")
