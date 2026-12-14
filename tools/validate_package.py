#!/usr/bin/env python3
"""Check the packed PS3 files against the staged files and report the manifest."""

import argparse
import hashlib
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import zlib


CONTENT_ID = "UP0001-PHSP00001_00-PHOSPHORPS300000"
FILES = ("ICON0.PNG", "PARAM.SFO", "USRDIR/EBOOT.BIN")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def validate_sfo(sfo):
    magic, version, keys, values, count = struct.unpack_from("<4sIIII", sfo)
    require(magic == b"\0PSF" and version == 0x101, "Invalid PARAM.SFO header")
    require(20 + 16 * count <= keys <= values <= len(sfo), "Invalid PARAM.SFO offsets")
    found = {}
    for i in range(count):
        name_offset, kind, size, maximum, offset = struct.unpack_from("<HHIII", sfo, 20 + i * 16)
        start = keys + name_offset
        require(start < values and size <= maximum <= len(sfo) - values - offset,
                "Invalid PARAM.SFO field")
        end = sfo.index(0, start, values)
        name = sfo[start:end].decode("ascii")
        raw = sfo[values + offset:values + offset + size]
        if kind == 0x0204:
            require(raw.endswith(b"\0"), f"Unterminated PARAM.SFO field {name}")
            found[name] = raw[:-1].decode("utf-8")
        elif kind == 0x0404:
            found[name] = struct.unpack("<I", raw)[0]
    require("REGION_DENY" not in found, "Unexpected region restriction")
    for key, value in {
        "TITLE_ID": "PHSP00001", "TITLE": "Phosphor PS3", "APP_VER": "01.00",
        "ATTRIBUTE": 0, "PS3_SYSTEM_VER": "01.8000", "SOUND_FORMAT": 1,
        "VERSION": "01.00", "CATEGORY": "HG", "BOOTABLE": 1, "RESOLUTION": 63
    }.items():
        require(found.get(key) == value, f"Unexpected PARAM.SFO field {key}")


def validate_png(data):
    require(data.startswith(b"\x89PNG\r\n\x1a\n"), "Invalid ICON0.PNG signature")
    require(struct.unpack_from(">I4sII", data, 8) == (13, b"IHDR", 320, 176),
            "Unexpected ICON0.PNG dimensions")
    pos = 8
    while pos < len(data):
        size, kind = struct.unpack_from(">I4s", data, pos)
        end = pos + 8 + size
        crc, = struct.unpack_from(">I", data, end)
        require(zlib.crc32(data[pos + 4:end]) == crc, "Invalid ICON0.PNG chunk CRC")
        pos = end + 4
        if kind == b"IEND":
            break
    require(kind == b"IEND" and pos == len(data), "Invalid ICON0.PNG ending")


def validate_self(data):
    magic, version, revision, kind = struct.unpack_from(">4sIHH", data)
    require((magic, version, kind) == (b"SCE\0", 2, 1) and revision < 0x8000,
            "EBOOT.BIN is not a retail-format SELF")
    app_info, elf_header = struct.unpack_from(">QQ", data, 0x28)
    app_type, = struct.unpack_from(">I", data, app_info + 12)
    require(app_type == 8, "EBOOT.BIN is not NPDRM")
    ident, elf_type, machine = struct.unpack_from(">16sHH", data, elf_header)
    require(ident[:7] == b"\x7fELF\x02\x02\x01" and (elf_type, machine) == (2, 21),
            "EBOOT.BIN does not contain a big-endian PowerPC64 executable")
    control_offset, control_size = struct.unpack_from(">QQ", data, 0x58)
    content_field = b"NPD\0" in data[control_offset:control_offset + control_size]
    require(content_field and CONTENT_ID.encode() in data[control_offset:control_offset + control_size],
            "EBOOT.BIN NPDRM content ID mismatch")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("pkg_tool", type=Path)
    parser.add_argument("staging", type=Path)
    args = parser.parse_args()
    package = args.package.resolve()
    data = package.read_bytes()
    magic, kind = struct.unpack_from(">4sI", data)
    items, length, start, size = struct.unpack_from(">IQQQ", data, 20)
    require(magic == b"\x7fPKG" and kind == 1, "Invalid PS3 debug PKG header")
    require(items == 4 and length == len(data) and start + size + 0x60 == length,
            "Invalid PKG length, data extent, or item count")
    require(data[48:96].rstrip(b"\0").decode("ascii") == CONTENT_ID, "PKG content ID mismatch")

    # Extraction normalizes paths and loses the PKG item types.
    listing = subprocess.check_output([args.pkg_tool.resolve(), "-l", package], text=True)
    records = re.findall(r"^\s*(raw data|directory|NPDRM SELF):\+\s+\d+: (.+)$",
                         listing, re.MULTILINE)
    require(set(records) == {
        ("raw data", "ICON0.PNG"), ("raw data", "PARAM.SFO"),
        ("directory", "USRDIR"), ("NPDRM SELF", "USRDIR/EBOOT.BIN")
    }, "Invalid PKG entry paths or executable type")

    with tempfile.TemporaryDirectory(prefix="phosphor-pkg-") as directory:
        subprocess.run([args.pkg_tool.resolve(), "-x", package], cwd=directory, check=True)
        extracted = Path(directory) / CONTENT_ID
        names = {path.relative_to(extracted).as_posix() for path in extracted.rglob("*")}
        require(names == set(FILES) | {"USRDIR"}, "Unexpected PKG manifest")
        for name, check in zip(FILES, (validate_png, validate_sfo, validate_self)):
            payload = (extracted / name).read_bytes()
            staged = (args.staging / name).read_bytes()
            # PSL1GHT may zero-pad an NPDRM item to 48 modulo 64.
            if name == "USRDIR/EBOOT.BIN" and len(payload) > len(staged):
                staged += bytes((48 - len(staged)) % 64)
            require(payload == staged, f"Packed {name} differs from staging")
            check(payload)
            print(f"{len(payload):>8}  {name}")

    print(f"{len(data):>8}  {package}")
    print(f"SHA-256  {hashlib.sha256(data).hexdigest()}")


if __name__ == "__main__":
    main()
