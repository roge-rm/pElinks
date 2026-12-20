#!/usr/bin/env python3
"""Make the trust and seed files for pElinks."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import secrets
import ssl
import struct


def tlv(data, offset, end, expected=None):
    start = offset
    if end - offset < 2:
        raise ValueError("Incomplete ASN.1 element")
    tag, length = data[offset:offset + 2]
    offset += 2
    if expected is not None and tag != expected:
        raise ValueError("Unexpected ASN.1 tag")
    if length & 0x80:
        width = length & 0x7F
        if not 1 <= width <= 4 or end - offset < width:
            raise ValueError("Invalid ASN.1 length")
        length = int.from_bytes(data[offset:offset + width], "big")
        offset += width
    if offset + length > end:
        raise ValueError("ASN.1 length exceeds the input")
    return start, offset, offset + length


def subject_name(der):
    _, certificate, end = tlv(der, 0, len(der), 0x30)
    _, offset, end = tlv(der, certificate, end, 0x30)
    if der[offset] == 0xA0:
        _, _, offset = tlv(der, offset, end, 0xA0)
    for tag in (0x02, 0x30, 0x30, 0x30):
        _, _, offset = tlv(der, offset, end, tag)
    start, _, stop = tlv(der, offset, end, 0x30)
    return der[start:stop]


def name_key(name):
    digest = hashlib.sha256()
    _, offset, end = tlv(name, 0, len(name), 0x30)
    while offset < end:
        _, member, offset = tlv(name, offset, end, 0x31)
        while member < offset:
            _, field, member = tlv(name, member, offset, 0x30)
            _, oid, value = tlv(name, field, member, 0x06)
            tag_offset, value_start, value_end = tlv(name, value, member)
            tag = name[tag_offset]
            value_data = name[value_start:value_end]
            if tag in (0x0C, 0x13):
                tag = 0x0C
                value_data = value_data.lower()
            oid_data = name[oid:value]
            digest.update(struct.pack(">BI", 0x06, len(oid_data)) + oid_data)
            digest.update(struct.pack(">BI", tag, len(value_data)) + value_data)
            digest.update(bytes([member < offset]))
    return digest.digest()[:8]


def pem_certificates(path):
    content = path.read_bytes()
    pattern = rb"-----BEGIN CERTIFICATE-----\s+.+?\s+-----END CERTIFICATE-----"
    return [ssl.PEM_cert_to_DER_cert(block.decode("ascii"))
            for block in re.findall(pattern, content, re.DOTALL)]


def bundle_bytes(source):
    if source is None:
        certs = ssl.create_default_context().get_ca_certs(binary_form=True)
    else:
        certs = pem_certificates(source)
    if not certs:
        raise ValueError("No CA certificates found")

    pack = bytearray(b"PLCA0002")
    for der in dict.fromkeys(certs):
        if not 0 < len(der) <= 8192:
            raise ValueError("CA certificate exceeds the pElinks size limit")
        name = subject_name(der)
        pack.extend(name_key(name))
        pack.extend(struct.pack(">H", len(der)))
        pack.extend(der)
    if len(pack) > 512 * 1024:
        raise ValueError("CA pack exceeds the pElinks size limit")
    return bytes(pack)


def make_bundle(output, source):
    output.write_bytes(bundle_bytes(source))


def make_seed(output):
    flags = os.O_CREAT | os.O_EXCL | os.O_WRONLY | getattr(os, "O_BINARY", 0)
    contents = secrets.token_bytes(48)
    fd = os.open(output, flags, 0o600)
    try:
        with os.fdopen(fd, "wb") as seed:
            seed.write(contents)
            seed.flush()
            os.fsync(seed.fileno())
    except OSError:
        output.unlink(missing_ok=True)
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True)
    bundle = commands.add_parser("bundle", help="pack the host trust store or a PEM bundle")
    bundle.add_argument("output", type=Path)
    bundle.add_argument("--pem", type=Path)
    bundle.set_defaults(make=lambda args: make_bundle(args.output, args.pem))
    seed = commands.add_parser("seed", help="create a private, unique 48-byte seed")
    seed.add_argument("output", type=Path)
    seed.set_defaults(make=lambda args: make_seed(args.output))
    args = parser.parse_args()
    try:
        args.make(args)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
