"""Upload an arcade application in Wi-Fi Update mode."""
import argparse
import hashlib
import http.client
from pathlib import Path
import subprocess

from arcade_wifi_key import read_key

SSID = "Arcade-Update"
TARGETS = ("launcher", "doom", "quake", "stunts", "nfs", "game1", "game2", "game3")


def connect(key):
    result = subprocess.run(
        ["nmcli", "--wait", "18", "device", "wifi", "connect", SSID, "password", key],
        capture_output=True,
        text=True,
    )
    if result.returncode:
        raise RuntimeError(f"Could not join {SSID}. Check that Wi-Fi Update is open.")


def upload(host, target, address, key):
    with address.open("rb") as image:
        length = address.stat().st_size
        if not 256 < length <= 0x200000:
            raise ValueError("Expected an application image of at most 2 MiB")
        digest = hashlib.file_digest(image, "sha256").hexdigest()
        image.seek(0)
        connection = http.client.HTTPConnection(host, timeout=120)
        try:
            connection.request("POST", f"/firmware/{target}", body=image, headers={
                "Content-Length": str(length),
                "Content-Type": "application/octet-stream",
                "X-Arcade-Key": key,
                "X-Image-SHA256": digest,
            })
            response = connection.getresponse()
            message = response.read().decode("utf-8", "replace").strip()
            if response.status != 200 or message != "OK verified":
                raise RuntimeError(f"Update failed ({response.status}): {message}")
        finally:
            connection.close()
    print(f"{target}: verified {length} bytes, SHA-256 {digest}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=TARGETS)
    parser.add_argument("image", type=Path)
    parser.add_argument("--host", default="192.168.4.1")
    parser.add_argument("--connect", action="store_true", help="Join the board's network with NetworkManager")
    args = parser.parse_args()
    try:
        key = read_key()
        if args.connect:
            connect(key)
        upload(args.host, args.target, args.image, key)
    except (OSError, http.client.HTTPException, RuntimeError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
