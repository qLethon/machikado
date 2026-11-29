"""Inspect an installed MicroVolts reference without changing any game files."""

import argparse
import configparser
import hashlib
import struct
import zlib
from pathlib import Path


def describe_patterns(path):
    data = path.read_bytes()
    minimum, maximum, variants = struct.unpack_from("<3I", data)
    if not (1 <= minimum <= maximum <= 64 and 1 <= variants <= 256):
        raise ValueError("Unrecognized shotgun pattern header")
    pairs = sum(range(minimum, maximum + 1)) * variants
    if len(data) != 12 + pairs * 8:
        raise ValueError("Shotgun pattern length disagrees with header")
    print(f"{path.name} SHA-256 {hashlib.sha256(data).hexdigest()}")
    entries = iter(struct.iter_unpack("<2I", data[12:]))
    for count in range(minimum, maximum + 1):
        patterns = [[next(entries) for _ in range(count)] for _ in range(variants)]
        centers = [sum(radius == 0 for _, radius in group) for group in patterns]
        print(f"{count} pellets, {variants} patterns, zero-radius entries {centers}")


def weapon_tables(archive):
    data = archive.read_bytes()
    header = struct.Struct("<IHHHHHIIIHH")
    offset = 0
    tables = {}
    while data[offset:offset + 4] == b"\xdd\x88\x55\x22":
        _, _, flags, _, _, _, crc, compressed, size, n, extra = header.unpack_from(data, offset)
        offset += header.size
        name = data[offset:offset + n]
        offset += n + extra + (compressed ^ 0xffffffff)
        if offset > len(data):
            raise ValueError("Truncated archive member")
        if name.lower() in (b"steam/weaponinfo.cdb", b"steam/weaponinfo_sign.cdb"):
            tables[name.lower()] = size ^ 0xffffffff, crc ^ 0xffffffff, bool(flags & 1)
    if len(tables) != 2:
        raise ValueError("Missing STEAM weapon table or schema")
    return tables


def read_table(path, reference):
    data = path.read_bytes()
    if (len(data), zlib.crc32(data)) != reference:
        raise ValueError(f"{path.name} differs from the installed member (size or CRC)")
    count, = struct.unpack_from("<I", data)
    if not 0 < count <= 512 or len(data) < 4 + 34 * count:
        raise ValueError("Unrecognized CDB column header")
    names = [data[4 + 30*i:4 + 30*(i+1)].split(b"\0")[0].decode("ascii") for i in range(count)]
    widths = struct.unpack_from(f"<{count}I", data, 4 + 30 * count)
    row_size = sum(widths)
    start = 4 + 34 * count
    if not row_size or (len(data) - start) % row_size:
        raise ValueError("CDB row sizes disagree with file length")
    columns = {}
    offset = 0
    for name, width in zip(names, widths):
        if width == 4:
            columns[name] = offset
        offset += width
    return data, columns, start, row_size


def describe_weapon(path, reference, weapon_id):
    data, columns, start, row_size = read_table(path, reference)
    for row in range(start, len(data), row_size):
        def value(name):
            return struct.unpack_from("<i", data, row + columns[name])[0]
        if value("wi_id") == weapon_id:
            print(f"Weapon {weapon_id}, raw integer fields in client table units")
            for name in columns:
                if name.startswith(("wi_dam", "wi_bullet_", "wi_bomb_", "wi_overheat", "wi_fire_",
                                    "wi_range", "wi_ability_", "wi_rand_dam", "wi_reload")):
                    print(f"  {name} = {value(name)}")
            return
    raise ValueError(f"Weapon ID {weapon_id} missing from the matched table")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("install", type=Path, help="Microvolts installation folder")
    parser.add_argument("--weapon-table", type=Path, help="Existing, readable STEAM/weaponinfo.cdb export")
    parser.add_argument("--weapon-schema", type=Path, help="Readable weaponinfo_sign.cdb to compare with the installation")
    parser.add_argument("--weapon-id", type=int, help="wi_id of the weapon to inspect")
    args = parser.parse_args()
    if (args.weapon_table is None) != (args.weapon_id is None):
        parser.error("Supply both --weapon-table and --weapon-id")
    data = args.install / "data"
    version = configparser.ConfigParser()
    version.read(data / "config/version.ini", encoding="utf-8-sig")
    print(f"MicroVolts client revision {version['ClientVersion']['Revision']}")
    describe_patterns(data / "shotgun.dat")
    tables = weapon_tables(data / "cgd.dip")
    for name, (size, crc, protected) in sorted(tables.items()):
        print(f"{name.decode()} size {size}, CRC32 {crc:08x}, protected {protected}")
    if args.weapon_schema:
        _, columns, _, _ = read_table(args.weapon_schema, tables[b"steam/weaponinfo_sign.cdb"][:2])
        print("Matching weapon schema fields:", ", ".join(columns))
    if args.weapon_table:
        describe_weapon(args.weapon_table, tables[b"steam/weaponinfo.cdb"][:2], args.weapon_id)


if __name__ == "__main__":
    main()
