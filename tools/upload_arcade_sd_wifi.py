"""Copy a file or a directory to the arcade microSD over Wi-Fi."""
import argparse
import hashlib
import http.client
from pathlib import Path, PurePosixPath

from arcade_wifi_key import read_key
from upload_arcade_wifi import connect


def upload_file(host, key, source, destination):
    with source.open("rb") as file:
        size = source.stat().st_size
        digest = hashlib.file_digest(file, "sha256").hexdigest()
        file.seek(0)
        connection = http.client.HTTPConnection(host, timeout=300)
        try:
            connection.request("POST", "/sd/upload", body=file, headers={
                "Content-Length": str(size),
                "Content-Type": "application/octet-stream",
                "X-Arcade-Key": key,
                "X-SD-Path": str(destination),
                "X-File-SHA256": digest,
            })
            response = connection.getresponse()
            message = response.read().decode("utf-8", "replace").strip()
            if response.status != 200 or message != "OK verified":
                raise RuntimeError(f"{destination}: HTTP {response.status}: {message}")
        finally:
            connection.close()
    print(f"{destination}: verified {size} bytes, SHA-256 {digest}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=PurePosixPath, help="Path relative to the microSD root")
    parser.add_argument("--host", default="192.168.4.1")
    parser.add_argument("--connect", action="store_true", help="Join Arcade-Update with NetworkManager")
    args = parser.parse_args()
    try:
        key = read_key()
        if args.connect:
            connect(key)
        if args.source.is_dir():
            for file in sorted(args.source.rglob("*")):
                if file.is_file() and not file.is_symlink():
                    upload_file(args.host, key, file, args.destination / file.relative_to(args.source))
        else:
            upload_file(args.host, key, args.source, args.destination)
    except (OSError, http.client.HTTPException, RuntimeError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
