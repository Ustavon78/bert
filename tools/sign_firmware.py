#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Sign a built ESP32 app image for Secure Boot v2 and check the result.

    python tools/sign_firmware.py \
        --input .pio/build/waveshare_esp32/firmware.bin \
        --key ~/secure-boot-key.pem \
        --board waveshare_esp32 --version 0.5.0

The output is dist/<board>_<version>.bin. This is the file that goes to the
admin page and to the GitHub release. The private key stays on this machine.

Requires esptool (provides espsecure). The same verification runs on the server
(backend/firmware_signature.py) and on the device (Secure Boot bootloader).
"""

import argparse
import hashlib
import importlib.util
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

VERSION_RE = re.compile(r"\d[0-9A-Za-z._-]{0,19}")
BOARD_RE = re.compile(r"[a-z0-9_]{1,30}")


def espsecure_command() -> list[str]:
    """Prefer the Python module, fall back to the command line tool."""
    if importlib.util.find_spec("espsecure") is not None:
        probe = subprocess.run([sys.executable, "-m", "espsecure", "--help"], capture_output=True)
        if probe.returncode == 0:
            return [sys.executable, "-m", "espsecure"]
    for name in ("espsecure", "espsecure.py"):
        found = shutil.which(name)
        if found:
            return [found]
    sys.exit("esptool/espsecure was not found. Install it with: pip install esptool")


def run(command: list[str], what: str) -> None:
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        print(result.stdout, end="")
        print(result.stderr, end="", file=sys.stderr)
        sys.exit(f"{what} failed (exit code {result.returncode})")


def main() -> None:
    parser = argparse.ArgumentParser(description="Sign a Bert firmware image (Secure Boot v2).")
    parser.add_argument("--input", required=True, help="built firmware.bin")
    parser.add_argument("--key", required=True, help="private Secure Boot key (PEM), kept offline")
    parser.add_argument("--board", required=True, help="board name, e.g. waveshare_esp32")
    parser.add_argument("--version", required=True, help="firmware version, e.g. 0.5.0")
    parser.add_argument("--out", default="dist", help="output folder (default: dist)")
    args = parser.parse_args()

    source = Path(args.input).expanduser().resolve()
    key = Path(args.key).expanduser().resolve()
    if not source.is_file():
        sys.exit(f"Input file not found: {source}")
    if not key.is_file():
        sys.exit(f"Key file not found: {key}")
    if not BOARD_RE.fullmatch(args.board):
        sys.exit("Board must be lower case a-z, 0-9 and _ (max 30 characters)")
    if not VERSION_RE.fullmatch(args.version):
        sys.exit("Version must start with a digit (a-z, A-Z, 0-9, . _ - are allowed)")
    if source.stat().st_size == 0 or source.read_bytes()[0] != 0xE9:
        sys.exit("This is not an ESP32 application image (first byte must be 0xE9)")

    repository = Path(__file__).resolve().parents[1]
    if repository in key.parents:
        print("WARNING: the private key is inside the repository. Move it out before you commit.")
    if key.stat().st_mode & 0o077:
        print("WARNING: the private key is readable by other users. Run: chmod 600 " + str(key))

    out_dir = Path(args.out).expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    target = out_dir / f"{args.board}_{args.version}.bin"
    espsecure = espsecure_command()

    with tempfile.TemporaryDirectory() as tmp:
        signed = Path(tmp) / target.name
        run(espsecure + ["sign_data", "--version", "2", "--keyfile", str(key),
                         "--output", str(signed), str(source)], "Signing")
        public = Path(tmp) / "secure-boot-key.pub.pem"
        run(espsecure + ["extract_public_key", "--version", "2", "--keyfile", str(key),
                         str(public)], "Extracting the public key")
        run(espsecure + ["verify_signature", "--version", "2", "--keyfile", str(public),
                         str(signed)], "Signature check")
        shutil.move(str(signed), target)

    data = target.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    print()
    print(f"Signed file: {target}")
    print(f"Board:       {args.board}")
    print(f"Version:     {args.version}")
    print(f"Size:        {len(data)} bytes")
    print(f"SHA-256:     {digest}")
    print()
    print("Release text:")
    print(f"  Version: {args.version}")
    print(f"  Board:   {args.board}")
    print(f"  SHA256:  {digest}")
    print()
    print("Upload this file in the admin page (Firmware) or attach it to the GitHub release.")
    print("Never upload the unsigned build.")


if __name__ == "__main__":
    main()
