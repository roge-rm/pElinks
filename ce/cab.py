#!/usr/bin/env python3
"""Build a pElinks CAB kit or make a private first-install CAB from one."""

import argparse
import os
from pathlib import Path
import secrets
import struct
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile


HERE = Path(__file__).resolve().parent
CAB_MAGIC = b"MSCF"
TEMPLATE_MAGIC = b"PLCT"
SEED_MARKER = b"PELINKS-SEED-TEMPLATE".ljust(48, b"!")


def checksum(data):
    whole = len(data) & ~3
    result = int.from_bytes(data[whole:], "big")
    for (word,) in struct.iter_unpack("<I", data[:whole]):
        result ^= word
    return result


def read_folder(cab, offset, count, limit):
    blocks = []
    data = bytearray()
    for _ in range(count):
        if offset + 8 > limit:
            raise ValueError("Incomplete cabinet data header")
        stored_sum, length, unpacked = struct.unpack_from("<IHH", cab, offset)
        start, end = offset + 8, offset + 8 + length
        if not length or length != unpacked or end > limit:
            raise ValueError("Invalid cabinet data block")
        if stored_sum and checksum(cab[offset + 4:end]) != stored_sum:
            raise ValueError("Cabinet data checksum failed")
        blocks.append((offset, len(data), length))
        data.extend(cab[start:end])
        offset = end
    if offset != limit:
        raise ValueError("Unexpected data after the cabinet folder")
    return blocks, data


def seed_template(cab, seed):
    if len(cab) < 44 or cab[:4] != TEMPLATE_MAGIC:
        raise ValueError("Expected a pElinks first-install template")
    size, = struct.unpack_from("<I", cab, 8)
    folders, _, flags = struct.unpack_from("<HHH", cab, 26)
    table_end = 36 + folders * 8
    if size != len(cab) or not folders or flags or table_end > size:
        raise ValueError("Unexpected cabinet header")
    headers = list(struct.iter_unpack("<IHH", cab[36:table_end]))
    limits = [header[0] for header in headers[1:]] + [size]
    found = []
    for (offset, count, compression), limit in zip(headers, limits):
        if compression or not table_end <= offset < limit <= size:
            raise ValueError("Expected uncompressed cabinet folders")
        blocks, data = read_folder(cab, offset, count, limit)
        if SEED_MARKER in data:
            found.append((blocks, data))
    if len(found) != 1 or found[0][1].count(SEED_MARKER) != 1:
        raise ValueError("Expected one seed placeholder in the cabinet data")

    blocks, data = found[0]
    position = data.index(SEED_MARKER)
    data[position:position + len(seed)] = seed
    result = bytearray(cab)
    result[:4] = CAB_MAGIC
    for offset, relative, length in blocks:
        if relative < position + len(seed) and relative + length > position:
            end = offset + 8 + length
            result[offset + 8:end] = data[relative:relative + length]
            struct.pack_into("<I", result, offset, checksum(result[offset + 4:end]))
    return result


def personalize(args):
    cabinet = seed_template(args.template.read_bytes(), secrets.token_bytes(len(SEED_MARKER)))
    flags = os.O_CREAT | os.O_EXCL | os.O_WRONLY | getattr(os, "O_BINARY", 0)
    fd = os.open(args.output, flags, 0o600)
    try:
        with os.fdopen(fd, "wb") as output:
            output.write(cabinet)
            output.flush()
            os.fsync(output.fileno())
    except OSError:
        args.output.unlink(missing_ok=True)
        raise


def build_cab(directory, args, files, template):
    directory.mkdir()
    for name in ("pElinks.exe", "pElinks.ca"):
        (directory / name).write_bytes(files[name])
    inf = args.inf.read_text(encoding="ascii")
    if template:
        inf = inf.replace("pElinks.ca=1", "pElinks.ca=1\npElinks.new=1")
        inf = inf.replace("pElinks.ca,,,0", "pElinks.ca,,,0\npElinks.new,,,0")
        (directory / "pElinks.new").write_bytes(SEED_MARKER)
    (directory / "pElinks.inf").write_bytes(inf.replace("\n", "\r\n").encode("ascii"))

    env = {**os.environ, "WINEPREFIX": str(args.wine_prefix), "WINEDEBUG": "-all"}
    result = subprocess.run(["wine", args.cabwiz, "pElinks.inf", "/err", "cabwiz.log"],
                            cwd=directory, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, check=False)
    output = directory / "pElinks.CAB"
    if result.returncode or not output.is_file():
        log = directory / "cabwiz.log"
        details = log.read_bytes() if log.exists() else result.stdout
        raise ValueError("CabWiz failed: " + details.decode(errors="replace").strip())
    cab = output.read_bytes()
    if cab[:4] != CAB_MAGIC:
        raise ValueError("CabWiz did not produce a cabinet")
    if template:
        cab = TEMPLATE_MAGIC + cab[4:]
        seed_template(cab, bytes(len(SEED_MARKER)))
    return cab


def build(args):
    from package import check_executable

    with ZipFile(args.portable) as portable:
        files = {name: portable.read(name) for name in ("pElinks.exe", "pElinks.ca")}
        target = check_executable(files["pElinks.exe"])
        if target in ("mobile", "hpcarm"):
            args.inf = HERE / f"pElinks-{target}.inf"
            default_prefix = ".wine-evc3-mobile"
            default_cabwiz = (r"C:\evc3\POCKTSDK\PROGRAM FILES\SUPPORT\ACTIVESYNCSDK"
                              r"\WINDOWS CE APPLICATION INSTALLATION\CABWIZ\CABWIZ.EXE")
        else:
            args.inf = HERE / "pElinks.inf"
            default_prefix = ".wine-evc3"
            default_cabwiz = r"C:\evc3\cd2\HPC30SDK\APPINST\BIN\CABWIZ.EXE"
        args.wine_prefix = (args.wine_prefix or Path.home() / default_prefix).resolve()
        args.cabwiz = args.cabwiz or default_cabwiz
        if not files["pElinks.ca"].startswith(b"PLCA0002"):
            raise ValueError("Expected a pElinks public CA bundle")
        portable_files = {}
        if args.include_portable:
            portable_files = {**files, "tls_setup.py": portable.read("tls_setup.py"),
                              "INSTALL.md": portable.read("INSTALL.md")}
        with tempfile.TemporaryDirectory(prefix="cab-", dir=args.output.resolve().parent) as path:
            regular = build_cab(Path(path) / "regular", args, files, False)
            template = build_cab(Path(path) / "template", args, files, True)
        with ZipFile(args.output, "x", compression=ZIP_DEFLATED) as kit:
            kit.writestr("pElinks.cab", regular)
            kit.writestr("pElinks.template", template)
            kit.write(__file__, "make-cab.py")
            kit.write(HERE / "CAB-INSTALL.md", "INSTALL.md")
            for name, content in portable_files.items():
                kit.writestr("portable/" + name, content)
            for name in portable.namelist():
                if name.startswith("notices/") or name == "CA-SOURCE.txt":
                    kit.writestr(name, portable.read(name))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True)
    make_kit = commands.add_parser("build", help="build a kit from a portable ZIP with CabWiz")
    make_kit.add_argument("portable", type=Path)
    make_kit.add_argument("output", type=Path)
    make_kit.add_argument("--include-portable", action="store_true",
                          help="include the files for running without a CAB install")
    make_kit.add_argument("--wine-prefix", type=Path)
    make_kit.add_argument("--cabwiz")
    make_kit.set_defaults(run=build)
    private = commands.add_parser("personalize", help="generate a CAB with a seed for one device")
    private.add_argument("output", type=Path)
    private.add_argument("--template", type=Path, default=HERE / "pElinks.template")
    private.set_defaults(run=personalize)
    args = parser.parse_args()
    try:
        args.run(args)
    except (OSError, ValueError, KeyError, struct.error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
