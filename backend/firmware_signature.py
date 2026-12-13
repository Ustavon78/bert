# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the Secure Boot v2 signature of an ESP32 app image.

The release build is signed offline with the Secure Boot key:

    espsecure.py sign_data --version 2 --keyfile secure-boot-key.pem ...

The signature is the last 4096-byte sector of the file. It contains up to three
1216-byte signature blocks (RSA-3072, SHA-256, RSA-PSS). This module checks the
block CRC, the image digest and the RSA signature with the **public** key.
The private key never comes near the server.

Set FIRMWARE_PUBLIC_KEY_FILE to the public key (PEM). The public key is not a
secret and belongs in the repository, e.g. firmware/keys/secure-boot-key.pub.pem.
Without a key, files are accepted but marked as "unchecked".
"""

import hashlib
import os
import struct
import zlib
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa, utils

SECTOR_SIZE = 4096
BLOCK_SIZE = 1216
MAX_BLOCKS = 3
MAGIC = 0xE7
VERSION_RSA = 0x02

_cache: dict[Path, tuple[float, int, dict]] = {}
_key_cache: tuple[float, rsa.RSAPublicKey] | None = None


def key_file() -> Path:
    return Path(os.getenv("FIRMWARE_PUBLIC_KEY_FILE", "firmware/keys/secure-boot-key.pub.pem"))


def load_public_key() -> rsa.RSAPublicKey | None:
    """The configured public key, or None when no key file is present."""
    global _key_cache
    path = key_file()
    if not path.is_file():
        return None
    mtime = path.stat().st_mtime
    if _key_cache and _key_cache[0] == mtime:
        return _key_cache[1]
    key = serialization.load_pem_public_key(path.read_bytes())
    if not isinstance(key, rsa.RSAPublicKey):
        raise ValueError("The firmware public key is not an RSA key")
    if key.key_size != 3072:
        raise ValueError(f"The firmware public key has {key.key_size} bits, expected 3072")
    _key_cache = (mtime, key)
    return key


def key_fingerprint() -> str | None:
    """SHA-256 of the public key (DER), short form for the admin page."""
    try:
        key = load_public_key()
    except (ValueError, OSError):
        return None
    if key is None:
        return None
    der = key.public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    return hashlib.sha256(der).hexdigest()


def inspect_firmware(path: Path) -> dict:
    """state: valid | invalid | unsigned | unchecked | error"""
    stat = path.stat()
    cached = _cache.get(path)
    if cached and cached[0] == stat.st_mtime and cached[1] == stat.st_size:
        return cached[2]
    result = _inspect(path)
    _cache[path] = (stat.st_mtime, stat.st_size, result)
    return result


def _inspect(path: Path) -> dict:
    try:
        key = load_public_key()
    except (ValueError, OSError) as error:
        return {"state": "error", "detail": str(error)[:200]}
    if key is None:
        return {"state": "unchecked", "detail": "No firmware public key configured"}

    data = path.read_bytes()
    if len(data) < SECTOR_SIZE or len(data) % SECTOR_SIZE:
        return {"state": "unsigned", "detail": "No signature sector (the file is not signed)"}

    image = data[:-SECTOR_SIZE]
    digest = hashlib.sha256(image).digest()
    sector = data[-SECTOR_SIZE:]
    detail = "No valid signature block"

    for number in range(MAX_BLOCKS):
        block = sector[number * BLOCK_SIZE:(number + 1) * BLOCK_SIZE]
        if len(block) != BLOCK_SIZE:
            break
        magic, version, block_digest, _n, _e, _rinv, _m, signature, crc = struct.unpack(
            "<BBxx32s384sI384sI384sI", block[:1200]
        )
        if magic != MAGIC or version != VERSION_RSA:
            continue
        if zlib.crc32(block[:1196]) & 0xFFFFFFFF != crc:
            detail = "Signature block CRC is wrong"
            continue
        if block_digest != digest:
            return {"state": "invalid", "detail": "Image digest does not match the signature block"}
        try:
            key.verify(
                signature[::-1], digest,
                padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32),
                utils.Prehashed(hashes.SHA256()),
            )
        except InvalidSignature:
            detail = "The signature was not made with the configured public key"
            continue
        return {"state": "valid", "detail": f"Signed by the configured key (block {number + 1})"}

    # A sector with only invalid blocks could be a damaged signed file.
    if any(sector[:BLOCK_SIZE]):
        return {"state": "invalid", "detail": detail}
    return {"state": "unsigned", "detail": "No signature block found"}


def require_signed() -> bool:
    """True when a public key is configured, so unsigned uploads are refused."""
    return key_file().is_file()
