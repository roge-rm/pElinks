#!/usr/bin/env python3
"""Make the Palm OS 5 certificate and private TLS seed databases."""

import argparse
import os
from pathlib import Path
import secrets
import struct
import sys

def database(name, kind, records):
    table = bytearray()
    offset = 78 + 8 * len(records) + 2
    for uid, record in enumerate(records, 1):
        table.extend(struct.pack(">II", offset, uid))
        offset += len(record)
    header = struct.pack(">32sHHIIIIII4s4sIIH", name, 0, 1,
                         0, 0, 0, 0, 0, 0, kind, b"pEln", len(records) + 1,
                         0, len(records))
    return header + table + b"\0\0" + b"".join(records)


def ca_database(pem):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "ce"))
    from tls_setup import bundle_bytes

    pack = bundle_bytes(pem)
    records = [pack[:8]]
    start = 8
    while start < len(pack):
        size = int.from_bytes(pack[start + 8:start + 10], "big")
        end = start + 10 + size
        records.append(pack[start:start + 8] + pack[start + 10:end])
        start = end
    return database(b"pElinks CA Roots", b"plCA", records)


def make_seed(output):
    data = database(b"pElinks TLS Seed", b"plSD", [secrets.token_bytes(48)])
    flags = os.O_CREAT | os.O_EXCL | os.O_WRONLY | getattr(os, "O_BINARY", 0)
    fd = os.open(output, flags, 0o600)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
    except OSError:
        output.unlink(missing_ok=True)
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    bundle = commands.add_parser("bundle", help="pack the host trust store or a PEM bundle")
    bundle.add_argument("output", type=Path)
    bundle.add_argument("--pem", type=Path)
    seed = commands.add_parser("seed", help="create a private, unique seed for one Palm")
    seed.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "seed":
            make_seed(args.output)
        else:
            args.output.write_bytes(ca_database(args.pem))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
