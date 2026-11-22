"""Build the native Stunts engine and its ESP32-S3 adapter."""

import argparse

from build_quake import build_project, find_pio
from prepare_stunts import ROOT, main as prepare


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pio", default=find_pio())
    options = parser.parse_args()
    prepare()
    build_project(ROOT / "firmware/stunts", options.pio)


if __name__ == "__main__":
    main()
