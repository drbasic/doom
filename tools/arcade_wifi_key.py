"""Keep the arcade Wi-Fi key in a local build input, shared by firmware and uploader."""
from pathlib import Path
import os
import re
import secrets

KEY_FILE = Path(__file__).resolve().parents[1] / ".tools/arcade-wifi.key"


def read_key():
    key = KEY_FILE.read_text().strip()
    if not re.fullmatch(r"[0-9a-f]{24}", key):
        raise ValueError(f"Invalid Wi-Fi key in {KEY_FILE}")
    return key


def prepare():
    KEY_FILE.parent.mkdir(exist_ok=True)
    try:
        with os.fdopen(os.open(KEY_FILE, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w") as key:
            key.write(secrets.token_hex(12) + "\n")
    except FileExistsError:
        pass
    body = f'#pragma once\nconstexpr char kArcadeWifiKey[] = "{read_key()}";\n'
    header = KEY_FILE.with_name("arcade_wifi_key.h")
    if not header.exists() or header.read_text() != body:
        with os.fdopen(os.open(header, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w") as output:
            output.write(body)


if __name__ == "__main__":
    prepare()
