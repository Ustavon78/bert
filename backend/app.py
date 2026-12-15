# SPDX-License-Identifier: GPL-3.0-or-later
"""HTTP API for the e-paper displays.

Run (development):  uvicorn app:app --reload
Run (network):      uvicorn app:app --host 0.0.0.0 --port 8000

Every endpoint except /api/health needs two headers:
    X-Device-Id: <6-digit device id>
    X-Token:     <device token>

Endpoints:
    POST /api/checkin                    device reports its state, server answers with an action
    GET  /api/image                      current image of the device (two bit planes, 96000 bytes)
    GET  /api/firmware/{board}/{ver}     firmware binary, only the version assigned to the device
    POST /api/enroll                     new device sends the code from its label
    GET  /api/enroll/status              is the device confirmed by an admin yet?
    GET  /api/ca                         the CA certificate (public, one line of base64)
    GET  /api/health                     liveness check (no authentication)

Firmware files live in FIRMWARE_DIR and are named <board>_<version>.bin,
for example waveshare_esp32_0.3.1.bin.
"""

import hashlib
import hmac
import logging
import os
import secrets
import time
from datetime import datetime
from pathlib import Path

from fastapi import Depends, FastAPI, Header, HTTPException, Request
from fastapi.responses import FileResponse, PlainTextResponse
from pydantic import BaseModel, Field
from sqlalchemy import select, text, update

import config  # noqa: F401  (loads the .env)
import provisioning
from db import (DEVICE_MODES, STATE_ENROLLED, STATE_PENDING, device_is_active, devices,
                engine, normalize_mode, normalize_state, state_is_active)
from admin_api import router as admin_router
from events import clean_text, record_event
from firmware_files import firmware_file, firmware_info
from firmware_signature import inspect_firmware, require_signed
from wake_schedule import in_ota_window, load_entries, sleep_seconds

IMAGE_DIR = Path(os.getenv("IMAGE_DIR", "images"))
# A deactivated device still checks in now and then, so that it notices when it is activated again.
DEACTIVATED_SLEEP_SECONDS = int(os.getenv("DEACTIVATED_SLEEP_SECONDS", "14400"))
# Requests per device and minute. A display normally sends one request per wake-up.
DEVICE_REQUESTS_PER_MINUTE = int(os.getenv("DEVICE_REQUESTS_PER_MINUTE", "60"))
# Seconds a device stays awake after our answer (download + refresh). The sleep time is
# shortened by this, so that the device wakes up close to the scheduled time.
BUSY_SECONDS = {"image": 40, "ota": 90}
# A device that was just confirmed has no image yet, and the renderer only draws for active
# devices. Until the first image is there, the device checks in again every few minutes
# (for this long after the enrollment) instead of sleeping for hours right after confirmation.
FIRST_IMAGE_POLL_SECONDS = int(os.getenv("FIRST_IMAGE_POLL_SECONDS", "120"))
FIRST_IMAGE_WINDOW_SECONDS = int(os.getenv("FIRST_IMAGE_WINDOW_SECONDS", "7200"))

log = logging.getLogger("uvicorn.error")

# Interactive docs (/docs) are off by default; set API_DOCS=1 in .env for development.
docs_enabled = os.getenv("API_DOCS", "0") == "1"
app = FastAPI(
    title="E-Paper Display API",
    docs_url="/docs" if docs_enabled else None,
    redoc_url=None,
    openapi_url="/openapi.json" if docs_enabled else None,
)

app.include_router(admin_router)

# Only needed while the admin web page is developed on another address/port than the API.
# In production nginx serves page and API from the same address, CORS stays off.
cors_origins = [o.strip() for o in os.getenv("ADMIN_CORS_ORIGINS", "").split(",") if o.strip()]
if cors_origins:
    from fastapi.middleware.cors import CORSMiddleware
    app.add_middleware(
        CORSMiddleware, allow_origins=cors_origins, allow_credentials=True,
        allow_methods=["GET", "POST", "PUT", "PATCH", "DELETE"],
        allow_headers=["Authorization", "Content-Type", "X-Requested-With"],
    )


# --------------------------------------------------------------------------
# Authentication
# --------------------------------------------------------------------------
def current_device(
        x_device_id: str = Header(max_length=12),
        x_token: str = Header(max_length=128),
):
    """Check device id and token. Unknown id and wrong token give the same answer."""
    with engine.connect() as conn:
        dev = conn.execute(select(devices).where(devices.c.id == x_device_id)).first()
    given = hashlib.sha256(x_token.encode()).hexdigest()
    expected = dev.token_hash if dev is not None else "0" * 64
    # Always compare (also for unknown ids) so the timing does not reveal valid ids.
    if not hmac.compare_digest(given, expected) or dev is None:
        raise HTTPException(status_code=401, detail="Unauthorized")
    if normalize_mode(dev.mode) not in DEVICE_MODES:
        log.warning("Device %s has the unknown mode %r and is treated as deactivated", dev.id, dev.mode)
    return dev


def require_active(dev) -> None:
    if not state_is_active(dev.state):
        raise HTTPException(status_code=403, detail="Device waits for its confirmation in the admin page")
    if not device_is_active(dev.mode):
        raise HTTPException(status_code=403, detail="Device deactivated")


# In-memory limit per device. nginx limits per address; this stops one device from
# filling the queue for all others.
_device_hits: dict[str, list[float]] = {}


def limited_device(dev=Depends(current_device)):
    now = time.monotonic()
    hits = [t for t in _device_hits.get(dev.id, []) if now - t < 60]
    if len(hits) >= DEVICE_REQUESTS_PER_MINUTE:
        log.warning("Device %s is sending too many requests", dev.id)
        raise HTTPException(status_code=429, detail="Too many requests", headers={"Retry-After": "60"})
    hits.append(now)
    _device_hits[dev.id] = hits
    if len(_device_hits) > 2000:  # forget devices that are gone
        for key in [k for k, v in _device_hits.items() if not v or now - v[-1] > 3600]:
            _device_hits.pop(key, None)
    return dev


# --------------------------------------------------------------------------
# Onboarding: a new display learns its id and token from the server
# --------------------------------------------------------------------------
# The enroll code is valid until the admin confirms. Limit per address, so that guessing is pointless.
ENROLL_PER_MINUTE = int(os.getenv("ENROLL_REQUESTS_PER_MINUTE", "5"))
_enroll_hits: dict[str, list[float]] = {}


def _limit_enroll(request: Request) -> None:
    address = request.client.host if request.client else "unknown"
    now = time.monotonic()
    hits = [t for t in _enroll_hits.get(address, []) if now - t < 60]
    if len(hits) >= ENROLL_PER_MINUTE:
        raise HTTPException(status_code=429, detail="Too many requests", headers={"Retry-After": "60"})
    hits.append(now)
    _enroll_hits[address] = hits
    if len(_enroll_hits) > 500:
        for key in [k for k, v in _enroll_hits.items() if not v or now - v[-1] > 3600]:
            _enroll_hits.pop(key, None)


class Enroll(BaseModel):
    code: str = Field(min_length=4, max_length=16)   # code from the label, valid until the confirmation
    fw: str = Field("", max_length=20)
    board: str = Field("", max_length=30)


@app.post("/api/enroll", status_code=201)
def enroll(body: Enroll, request: Request):
    """A display sends the code from its label and gets its id and token.

    The device is `enrolled` afterwards, not `active`: an admin still has to confirm it.
    The code stays valid until the confirmation, so the device can repeat the enrollment
    (for example after a reset) without a new label. confirm_device() clears it.
    """
    _limit_enroll(request)
    code = body.code.strip().upper()
    token = secrets.token_urlsafe(32)
    now = _now()
    with engine.begin() as conn:
        dev = conn.execute(select(devices).where(devices.c.enroll_code == code)).first()
        if dev is None or normalize_state(dev.state) not in (STATE_PENDING, STATE_ENROLLED):
            log.warning("Enroll with an unknown or used code from %s", request.client.host if request.client else "?")
            raise HTTPException(status_code=404, detail="Unknown or already used setup code")
        conn.execute(update(devices).where(devices.c.id == dev.id).values(
            token_hash=hashlib.sha256(token.encode()).hexdigest(),
            state=STATE_ENROLLED, enrolled_at=now,
            board=body.board or dev.board, reported_fw=body.fw or dev.reported_fw,
        ))
        record_event("setup", f"Gerät {dev.id} hat sich mit seinem Etikett gemeldet",
                     device_id=dev.id, conn=conn)
    return {"id": dev.id, "token": token, "state": STATE_ENROLLED}


@app.get("/api/enroll/status")
def enroll_status(dev=Depends(current_device)):
    """The device asks whether the admin has confirmed it yet."""
    return {"id": dev.id, "state": normalize_state(dev.state), "room": dev.room, "name": dev.name}


@app.get("/api/ca")
def get_ca():
    """The CA certificate as one line of base64. Public data, no authentication.

    A device that has no CA yet downloads it and checks the fingerprint from its label.
    """
    text_ca = provisioning.ca_text()
    if not text_ca:
        raise HTTPException(status_code=404, detail="No CA certificate on the server")
    return PlainTextResponse(text_ca + "\n", headers={"Cache-Control": "no-store"})


# --------------------------------------------------------------------------
# Check-in
# --------------------------------------------------------------------------
def _now() -> datetime:
    """Current local time (a separate function so tests can replace it)."""
    return datetime.now()


class Checkin(BaseModel):
    hash: str = Field("", max_length=64)       # hash of the image currently shown
    fw: str = Field("", max_length=20)         # running firmware version
    board: str = Field("", max_length=30)      # board type, selects the firmware file
    batt_mv: int | None = Field(None, ge=0, le=10000)
    rssi: int | None = Field(None, ge=-150, le=0)
    err: str = Field("", max_length=100)       # last error of the device (e.g. a failed update)
    setup: bool = False                        # settings were changed on the device
    sb: bool | None = None                     # Secure Boot enabled
    fe: bool | None = None                     # Flash Encryption enabled


def decide_action(dev, body: Checkin, now: datetime, firmware_available: bool) -> str:
    """Firmware update first, then new image, otherwise nothing to do."""
    ota_wanted = bool(dev.desired_fw) and dev.desired_fw != body.fw
    # Updates are installed at night (OTA_WINDOW), unless they are forced.
    ota_allowed = dev.ota_force or (
            (dev.ota_after is None or now >= dev.ota_after) and in_ota_window(now)
    )
    if ota_wanted and ota_allowed:
        if firmware_available:
            return "ota"
        log.warning("Device %s should get firmware %s for board %r, but the file is missing",
                    dev.id, dev.desired_fw, body.board)
    if dev.desired_hash and dev.desired_hash != body.hash:
        return "image"
    return "none"


@app.post("/api/checkin")
def checkin(body: Checkin, dev=Depends(limited_device)):
    # A device that waits for its confirmation gets nothing. A deactivated device still checks in:
    # the answer "deactivated" tells it to sleep long, and this is how it notices its activation.
    if not state_is_active(dev.state):
        raise HTTPException(status_code=403, detail="Device waits for its confirmation in the admin page")
    now = _now()
    values = {"last_seen": now, "reported_hash": body.hash or None}
    events: list[tuple[str, str, str]] = []  # (kind, level, message)
    if body.fw:
        values["reported_fw"] = body.fw
    if body.batt_mv is not None:
        values["batt_mv"] = body.batt_mv
    if body.rssi is not None:
        values["rssi"] = body.rssi
    if body.board:
        values["board"] = body.board
    if body.err:
        error = clean_text(body.err, 100)
        log.warning("Device %s (room %s) reports: %s", dev.id, dev.room, error)
        values["last_error"] = error
        values["last_error_at"] = now
        events.append(("device", "warning", f"Fehler vom Gerät: {error}"))
    if body.setup:
        values["setup_used_at"] = now
        events.append(("setup", "info", "Einrichtung am Gerät wurde benutzt"))
    if body.sb is not None:
        values["secure_boot"] = body.sb
        if body.sb != dev.secure_boot:
            events.append(("device", "info", "Secure Boot " + ("aktiv" if body.sb else "nicht aktiv")))
    if body.fe is not None:
        values["flash_encryption"] = body.fe
        if body.fe != dev.flash_encryption:
            events.append(("device", "info", "Flash Encryption " + ("aktiv" if body.fe else "nicht aktiv")))

    sleep = DEACTIVATED_SLEEP_SECONDS
    fw_path = None
    if not device_is_active(dev.mode):
        action = "deactivated"
    else:
        if dev.desired_fw and dev.desired_fw != body.fw:
            fw_path = firmware_file(body.board, dev.desired_fw)
        action = decide_action(dev, body, now, fw_path is not None)
        with engine.connect() as conn:
            entries = load_entries(conn)
        # Without schedule entries the fixed per-device sleep time is used.
        sleep = sleep_seconds(now, entries, dev.id, BUSY_SECONDS.get(action, 0), dev.sleep_seconds)
        # A freshly confirmed device has no image on its display yet and none rendered yet:
        # let it wake up soon again until the first image is there.
        if (dev.desired_hash is None and dev.reported_hash is None and dev.confirmed_at is not None
                and (now - dev.confirmed_at).total_seconds() < FIRST_IMAGE_WINDOW_SECONDS):
            sleep = min(sleep, FIRST_IMAGE_POLL_SECONDS)
        # The update is done once the device reports the desired version.
        if dev.desired_fw and body.fw == dev.desired_fw and (dev.ota_force or dev.ota_after):
            values["ota_force"] = False
            values["ota_after"] = None
            values["last_error"] = None  # a successful update clears the old error
            values["last_error_at"] = None

    with engine.begin() as conn:
        conn.execute(update(devices).where(devices.c.id == dev.id).values(**values))
        for kind, level, message in events:
            record_event(kind, message, level=level, device_id=dev.id, conn=conn)

    if action == "ota":
        log.info("Device %s (room %s) installs firmware %s", dev.id, dev.room, dev.desired_fw)
    answer: dict = {"action": action, "sleep": sleep}
    if action == "ota":
        size, digest = firmware_info(fw_path)
        answer.update(fw=dev.desired_fw, size=size, sha256=digest)
    # A pending image is always announced, even next to an update: if the device skips the
    # update (e.g. after failures) it can still refresh its display.
    if action in ("image", "ota") and dev.desired_hash and dev.desired_hash != body.hash:
        answer["hash"] = dev.desired_hash
    return answer


# --------------------------------------------------------------------------
# Downloads
# --------------------------------------------------------------------------
@app.get("/api/image")
def get_image(dev=Depends(limited_device)):
    """Send the current image. The device must store the hash from X-Image-Hash."""
    require_active(dev)
    if not dev.desired_hash:
        raise HTTPException(status_code=404, detail="No image yet")
    path = IMAGE_DIR / f"{dev.id}_{dev.desired_hash[:16]}.bin"
    if not path.is_file():
        raise HTTPException(status_code=404, detail="Image not found")
    return FileResponse(
        path, media_type="application/octet-stream",
        headers={"X-Image-Hash": dev.desired_hash, "Cache-Control": "no-store"},
    )


@app.get("/api/firmware/{board}/{version}")
def get_firmware(board: str, version: str, dev=Depends(limited_device)):
    """Send the firmware, but only the version and board assigned to this device."""
    require_active(dev)
    if version != dev.desired_fw:
        raise HTTPException(status_code=403, detail="Version not allowed")
    if dev.board and board != dev.board:
        raise HTTPException(status_code=403, detail="Board not allowed")
    path = firmware_file(board, version)
    if path is None:
        raise HTTPException(status_code=404, detail="Firmware not found")
    signature = inspect_firmware(path)
    if require_signed() and signature["state"] != "valid":
        log.error("Refusing firmware %s for device %s: %s", path.name, dev.id, signature["detail"])
        record_event("firmware", f"Download abgelehnt: {path.name} ({signature['detail']})",
                     level="error", device_id=dev.id)
        raise HTTPException(status_code=403, detail="Firmware signature is not valid")
    return FileResponse(path, media_type="application/octet-stream")


@app.get("/api/health")
def health():
    with engine.connect() as conn:
        conn.execute(text("select 1"))
    return {"status": "ok"}