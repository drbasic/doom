"""Prepare the official pinned Bluepad32 Arduino SDK for PlatformIO."""
import argparse
import hashlib
import json
from pathlib import Path
import urllib.request
import zipfile

VERSION = "4.1.0"
SHA256 = "2b4916baba6c8d4e40b0330e12dd6a21ca7b95540337e6c2d2713831ccf3c394"
URL = f"https://github.com/ricardoquesada/esp32-arduino-lib-builder/releases/download/{VERSION}/esp32-bluepad32-{VERSION}.zip"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, help="Use an already downloaded SDK archive")
    args = parser.parse_args()
    tools = Path(__file__).resolve().parents[1] / ".tools"
    tools.mkdir(exist_ok=True)
    archive = args.archive or tools / f"esp32-bluepad32-{VERSION}.zip"
    if not archive.exists():
        print(f"Downloading {URL}", flush=True)
        urllib.request.urlretrieve(URL, archive)
    digest = hashlib.sha256()
    with archive.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    if digest.hexdigest() != SHA256:
        raise SystemExit("Bluepad32 archive SHA-256 mismatch")
    destination = tools / "bluepad32-sdk"
    with zipfile.ZipFile(archive) as sdk:
        sdk.extractall(destination)
    framework = destination / f"esp32-bluepad32-{VERSION}"
    manifest_path = framework / "package.json"
    manifest = json.loads(manifest_path.read_text())
    # The upstream archive uses another package name and stale version metadata.
    # PlatformIO's Espressif builder requires this exact framework package name.
    manifest["name"] = "framework-arduinoespressif32"
    manifest["version"] = VERSION
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Prepared Bluepad32 {VERSION}, SHA-256 verified: {framework}")


if __name__ == "__main__":
    main()
