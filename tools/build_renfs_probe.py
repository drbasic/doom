"""Build the ESP32-S3 port of ReNFS."""
import argparse
import subprocess

from arcade_wifi_key import prepare as prepare_wifi_key
from build_quake import ROOT, build_project, find_pio

REVISION = "7159bb974ffa1d466174e8edb512e78821cfe70d"


def prepare_config(checkout):
    source = (checkout / "port/src/config.c").read_text()
    stack_buffer = "    unsigned char d[CONFIG_SIZE + 1];"
    if source.count(stack_buffer) != 1:
        raise RuntimeError("Unexpected ReNFS configuration reader")
    # The race runs on one task. Keep its temporary configuration buffer in
    # the same PSRAM-backed BSS as the rest of config.c.
    patched = source.replace(stack_buffer, "    static unsigned char d[CONFIG_SIZE + 1];")
    target = ROOT / ".tools/renfs-esp32/config.c"
    target.parent.mkdir(exist_ok=True)
    if not target.exists() or target.read_text() != patched:
        target.write_text(patched)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pio", default=find_pio())
    args = parser.parse_args()
    checkout = ROOT / ".tools/renfs"
    checkout.parent.mkdir(exist_ok=True)
    if not checkout.exists():
        subprocess.run(["git", "clone", "--no-checkout", "https://github.com/ItsDanik/ReNFS.git", checkout], check=True)
    current = subprocess.check_output(["git", "-C", checkout, "rev-parse", "HEAD"], text=True).strip()
    if current != REVISION or not (checkout / "port/src/raster.c").exists():
        subprocess.run(["git", "-C", checkout, "checkout", "--detach", REVISION], check=True)
    prepare_config(checkout)
    prepare_wifi_key()
    build_project(ROOT / "firmware/renfs-probe", args.pio)


if __name__ == "__main__":
    main()
