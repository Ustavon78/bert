# SPDX-License-Identifier: GPL-3.0-or-later
"""Setup label for a new display: QR code, one-time enroll code and the school WLAN profile.

The label carries everything the display needs before it is in the real WLAN:

    {"v":1,"s":"<wlan>","p":"<pass>","s2":"","p2":"","u":"https://server","u2":"",
     "c":"<enroll code>","a":"<setup WLAN password>","f":"<CA fingerprint>"}

`f` is the first 16 hex characters of the SHA-256 of certs/public/ca.b64. The display downloads
the CA over HTTPS without checking it and compares that fingerprint. A wrong CA is refused, so no
attacker on the way can replace it. The CA itself stays out of the repo and out of the firmware.

The QR text is  http://192.168.4.1/#d=<base64url(json)>. A normal camera app opens the setup page
of the display with that fragment; the page reads it, so nobody types the WLAN data.
"""

import base64
import hashlib
import io
import json
import os
from datetime import datetime
from pathlib import Path

import qrcode
import qrcode.image.svg
from sqlalchemy import insert, select, update

import config  # noqa: F401  (loads the .env)
from db import engine, setup_profile

SETUP_AP_URL = "http://192.168.4.1/"
CA_B64_FILE = Path(os.getenv("CA_B64_FILE", "certs/public/ca.b64"))
PUBLIC_URL = os.getenv("PUBLIC_URL", "").rstrip("/")


def ca_text() -> str:
    """The CA certificate as one line of base64 (public part only). Empty if not created yet."""
    try:
        return CA_B64_FILE.read_text().strip() if CA_B64_FILE.is_file() else ""
    except OSError:
        return ""


def ca_pin() -> str:
    """First 16 hex characters of the SHA-256 of ca.b64. Pins the CA for the setup label."""
    text = ca_text()
    return hashlib.sha256(text.encode()).hexdigest()[:16] if text else ""


def load_profile() -> dict:
    """The school WLAN from the panel. Empty strings when nothing is saved yet."""
    with engine.connect() as conn:
        row = conn.execute(select(setup_profile).where(setup_profile.c.id == 1)).first()
    keys = ("ssid", "password", "ssid2", "password2")
    return {key: (getattr(row, key) or "") if row is not None else "" for key in keys}


def save_profile(ssid: str, password: str, ssid2: str, password2: str) -> dict:
    values = {"ssid": ssid, "password": password, "ssid2": ssid2, "password2": password2,
              "updated_at": datetime.now()}
    with engine.begin() as conn:
        exists = conn.execute(select(setup_profile.c.id).where(setup_profile.c.id == 1)).first()
        if exists:
            conn.execute(update(setup_profile).where(setup_profile.c.id == 1).values(**values))
        else:
            conn.execute(insert(setup_profile).values(id=1, **values))
    return load_profile()


def qr_payload(device) -> dict:
    """Everything the label puts into the QR code. The token is not part of it."""
    profile = load_profile()
    payload = {
        "v": 1,
        "s": profile["ssid"], "p": profile["password"],
        "s2": profile["ssid2"], "p2": profile["password2"],
        "u": PUBLIC_URL,
        "u2": "",
        "c": device.enroll_code or "",
        "a": device.setup_code or "",
        "f": ca_pin() if (PUBLIC_URL or "").startswith("https://") else "",
    }
    return payload


def qr_text(device) -> str:
    """The text inside the QR code: a link to the setup page plus the data after the hash.

    The part after '#' never reaches a server. It stays on the phone and goes only to the display.
    """
    raw = json.dumps(qr_payload(device), separators=(",", ":"), ensure_ascii=False).encode()
    encoded = base64.urlsafe_b64encode(raw).decode().rstrip("=")
    return f"{SETUP_AP_URL}#d={encoded}"


def qr_svg(text: str) -> bytes:
    """The QR code as SVG (prints well, no image library needed)."""
    code = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M, box_size=10, border=2)
    code.add_data(text)
    code.make(fit=True)
    image = code.make_image(image_factory=qrcode.image.svg.SvgPathImage)
    buffer = io.BytesIO()
    image.save(buffer)
    return buffer.getvalue()
