#!/usr/bin/env python3
"""Make a portable peLinks ZIP for the HP 360LX."""

import argparse
from datetime import date
import hashlib
from pathlib import Path
import struct
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile

from tls_setup import make_bundle


ROOT = Path(__file__).resolve().parent.parent
UPSTREAM = ROOT / "upstream"


def check_executable(image):
    if len(image) < 64 or image[:2] != b"MZ":
        raise ValueError("Expected a Windows CE executable")
    pe = struct.unpack_from("<I", image, 60)[0]
    if pe > len(image) - 94 or image[pe:pe + 4] != b"PE\0\0":
        raise ValueError("Expected a PE executable")
    machine = struct.unpack_from("<H", image, pe + 4)[0]
    optional_size, flags = struct.unpack_from("<HH", image, pe + 20)
    magic = struct.unpack_from("<H", image, pe + 24)[0]
    version = struct.unpack_from("<HH", image, pe + 72)
    subsystem = struct.unpack_from("<H", image, pe + 92)[0]
    if (machine != 0x1A2 or optional_size < 70 or flags & 0x2000
            or magic != 0x10B or version != (2, 0) or subsystem != 9):
        raise ValueError("Expected a Windows CE 2.0 SH3 executable")


def stb_notice():
    header = (UPSTREAM / "src/terminal/stb_image.h").read_text(encoding="utf-8")
    start = header.index("ALTERNATIVE A - MIT License")
    end = header.index("ALTERNATIVE B - Public Domain", start)
    return header[start:end].rstrip("-\n") + "\n"


def write_package(args):
    executable = args.exe.read_bytes()
    check_executable(executable)
    if not args.ca_source.strip() or len(args.ca_source.splitlines()) != 1:
        raise ValueError("Describe the public CA source on one line")
    original_pem = args.ca_pem.read_bytes()
    with tempfile.TemporaryDirectory(prefix="pelinks-package-") as directory:
        pem = Path(directory) / "roots.pem"
        pem.write_bytes(original_pem)
        trust = Path(directory) / "pelinks.ca"
        make_bundle(trust, pem)
        trust_pack = trust.read_bytes()
    ca_notice = (
        f"Public CA source: {args.ca_source}\n"
        f"Source date: {args.ca_date.isoformat()}\n"
        f"PEM SHA-256: {hashlib.sha256(original_pem).hexdigest()}\n"
        f"peLinks pack SHA-256: {hashlib.sha256(trust_pack).hexdigest()}\n"
    )
    files = {
        "peLinks.exe": executable,
        "pelinks.ca": trust_pack,
        "CA-SOURCE.txt": ca_notice,
        "INSTALL.md": (ROOT / "ce/INSTALL.md").read_bytes(),
        "tls_setup.py": (ROOT / "ce/tls_setup.py").read_bytes(),
        "notices/AUTHORS": (UPSTREAM / "AUTHORS").read_bytes(),
        "notices/ELinks-COPYING.txt": (UPSTREAM / "COPYING").read_bytes(),
        "notices/Mbed-TLS-LICENSE.txt": args.mbedtls_license.read_bytes(),
        "notices/stb-image.txt": stb_notice(),
        "notices/ca-source.pem": original_pem,
    }
    if args.ca_license:
        files["notices/CA-LICENSE.txt"] = args.ca_license.read_bytes()
    with ZipFile(args.output, "x", compression=ZIP_DEFLATED) as archive:
        for name, contents in files.items():
            archive.writestr(name, contents)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new ZIP path")
    parser.add_argument("--exe", type=Path, default=ROOT / "build/ce/peLinks.exe")
    parser.add_argument("--ca-pem", type=Path, required=True)
    parser.add_argument("--ca-source", required=True, help="public CA bundle source or URL")
    parser.add_argument("--ca-date", type=date.fromisoformat, required=True,
                        help="CA source date (YYYY-MM-DD)")
    parser.add_argument("--ca-license", type=Path, help="licence text for the CA source")
    parser.add_argument("--mbedtls-license", type=Path,
                        default=ROOT.parent / "pMail/third_party/mbedtls/LICENSE")
    args = parser.parse_args()
    try:
        write_package(args)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
