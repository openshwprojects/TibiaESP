#!/usr/bin/env python3
"""
tools/pack_map.py - Packs loose Tibia 7.72 / RealOTS sector files (.sec)
into a single compressed binary archive: world.pak.

Archive Layout:
  Header (16 bytes):
    - Magic: 'TIBPAK01' (8 bytes)
    - Sector Count: uint32_t (4 bytes)
    - Index Offset: uint32_t (4 bytes)
  Payloads (concatenated zlib compressed sector text chunks)
  Index Table:
    - Sector X: uint16_t (2 bytes)
    - Sector Y: uint16_t (2 bytes)
    - Sector Z: uint8_t  (1 byte)
    - Flags:    uint8_t  (1 byte, 0x01 = zlib)
    - Offset:   uint32_t (4 bytes)
    - CompSize: uint32_t (4 bytes)
    - OrigSize: uint32_t (4 bytes)
    (18 bytes per sector entry)
"""

import os
import sys
import zlib
import struct
import argparse
import glob

MAGIC = b"TIBPAK01"
FLAG_ZLIB = 0x01

REGION_BOUNDS = {
    "rookgaard": {
        "min_sx": 998, "max_sx": 1006,
        "min_sy": 1001, "max_sy": 1009,
    },
    "thais": {
        "min_sx": 1008, "max_sx": 1015,
        "min_sy": 1004, "max_sy": 1011,
    },
    "carlin": {
        "min_sx": 1008, "max_sx": 1015,
        "min_sy": 990, "max_sy": 997,
    },
    "kazordoon": {
        "min_sx": 1016, "max_sx": 1023,
        "min_sy": 995, "max_sy": 1002,
    },
    "venore": {
        "min_sx": 1025, "max_sx": 1035,
        "min_sy": 998, "max_sy": 1009,
    },
    "ab": {
        "min_sx": 1018, "max_sx": 1025,
        "min_sy": 985, "max_sy": 993,
    },
    "edron": {
        "min_sx": 1034, "max_sx": 1043,
        "min_sy": 987, "max_sy": 1001,
    },
}

def filter_by_regions(source_dir, regions):
    regions = [r.strip().lower() for r in regions]
    if "all" in regions:
        return sorted(glob.glob(os.path.join(source_dir, "*.sec")))

    all_files = glob.glob(os.path.join(source_dir, "*.sec"))
    matched = []
    for p in all_files:
        base = os.path.basename(p)
        parts = base[:-4].split("-")
        if len(parts) != 3:
            continue
        try:
            sx, sy, sz = int(parts[0]), int(parts[1]), int(parts[2])
        except ValueError:
            continue

        include = False
        for reg in regions:
            if reg in REGION_BOUNDS:
                b = REGION_BOUNDS[reg]
                if b["min_sx"] <= sx <= b["max_sx"] and b["min_sy"] <= sy <= b["max_sy"]:
                    include = True
                    break
        if include:
            matched.append(p)

    return sorted(matched)

def pack_files(file_paths, output_file, compression_level=9):
    if not file_paths:
        print("Error: no sector files provided to pack.", file=sys.stderr)
        return False

    print(f"Packing {len(file_paths)} sector files into '{output_file}'...")

    entries = []
    payloads = bytearray()
    current_offset = 16  # After 16-byte header
    total_uncompressed = 0

    for i, filepath in enumerate(file_paths):
        fname = os.path.basename(filepath)
        parts = fname[:-4].split("-")
        if len(parts) != 3:
            continue
        try:
            sx = int(parts[0])
            sy = int(parts[1])
            sz = int(parts[2])
        except ValueError:
            continue

        with open(filepath, "rb") as f:
            raw_data = f.read()

        uncomp_size = len(raw_data)
        total_uncompressed += uncomp_size

        comp_data = zlib.compress(raw_data, level=compression_level)
        comp_size = len(comp_data)

        entries.append({
            "sx": sx,
            "sy": sy,
            "sz": sz,
            "flags": FLAG_ZLIB,
            "offset": current_offset,
            "comp_size": comp_size,
            "uncomp_size": uncomp_size
        })

        payloads.extend(comp_data)
        current_offset += comp_size

        if (i + 1) % 200 == 0 or (i + 1) == len(file_paths):
            print(f"  Processed {i + 1}/{len(file_paths)} sectors...")

    index_offset = current_offset
    index_table = bytearray()
    for e in entries:
        index_table.extend(struct.pack(
            "<HHBBIII",
            e["sx"],
            e["sy"],
            e["sz"],
            e["flags"],
            e["offset"],
            e["comp_size"],
            e["uncomp_size"]
        ))

    header = struct.pack("<8sII", MAGIC, len(entries), index_offset)

    os.makedirs(os.path.dirname(os.path.abspath(output_file)), exist_ok=True)
    with open(output_file, "wb") as f:
        f.write(header)
        f.write(payloads)
        f.write(index_table)

    total_packed = len(header) + len(payloads) + len(index_table)
    ratio = (total_packed / total_uncompressed * 100.0) if total_uncompressed else 0

    print(f"\nSuccessfully packed {len(entries)} sectors into '{output_file}':")
    print(f"  Uncompressed Size: {total_uncompressed:,} bytes ({total_uncompressed/(1024*1024):.2f} MB)")
    print(f"  Packed Size:       {total_packed:,} bytes ({total_packed/(1024*1024):.2f} MB)")
    print(f"  Compression Ratio: {ratio:.1f}% ({100-ratio:.1f}% space savings)")
    print(f"  Index Table Size:  {len(index_table):,} bytes ({len(index_table)/1024:.1f} KB)")
    return True

def pack_directory(input_dir, output_file, compression_level=9):
    if not os.path.isdir(input_dir):
        print(f"Error: input directory '{input_dir}' not found.", file=sys.stderr)
        return False

    sec_files = [os.path.join(input_dir, f) for f in sorted(os.listdir(input_dir)) if f.endswith(".sec")]
    if not sec_files:
        print(f"Error: no .sec files found in '{input_dir}'.", file=sys.stderr)
        return False

    return pack_files(sec_files, output_file, compression_level=compression_level)

def verify_pak(pak_file):
    if not os.path.isfile(pak_file):
        print(f"Error: pak file '{pak_file}' not found.", file=sys.stderr)
        return False

    with open(pak_file, "rb") as f:
        header = f.read(16)
        if len(header) < 16:
            print("Error: header too short.", file=sys.stderr)
            return False
        magic, count, index_offset = struct.unpack("<8sII", header)
        if magic != MAGIC:
            print(f"Error: invalid magic {magic}.", file=sys.stderr)
            return False

        f.seek(index_offset)
        index_bytes = f.read(count * 18)
        if len(index_bytes) < count * 18:
            print(f"Error: index table truncated.", file=sys.stderr)
            return False

        print(f"Verifying {count} sectors in archive '{pak_file}'...")
        for i in range(count):
            entry = struct.unpack("<HHBBIII", index_bytes[i*18 : (i+1)*18])
            sx, sy, sz, flags, offset, comp_size, uncomp_size = entry
            f.seek(offset)
            comp_data = f.read(comp_size)
            if len(comp_data) != comp_size:
                print(f"Error: payload truncated for sector {sx}-{sy}-{sz}.", file=sys.stderr)
                return False
            raw_data = zlib.decompress(comp_data)
            if len(raw_data) != uncomp_size:
                print(f"Error: decompressed size mismatch for {sx}-{sy}-{sz}: expected {uncomp_size}, got {len(raw_data)}.", file=sys.stderr)
                return False

    print("Verification SUCCESS: All sectors decompressed cleanly!")
    return True

def main():
    parser = argparse.ArgumentParser(description="Pack Tibia sector files (.sec) into world.pak")
    parser.add_argument("input_dir", nargs="?", default="data/rookgaard/origmap", help="Input directory containing .sec files")
    parser.add_argument("output_file", nargs="?", default="data/rookgaard/world.pak", help="Output world.pak file path")
    parser.add_argument("--regions", help="Comma-separated region names to pack (e.g. rookgaard,thais,carlin)")
    parser.add_argument("--source-dir", default="data/realots-map/origmap", help="Source directory when using --regions")
    parser.add_argument("--verify", action="store_true", help="Verify the output archive after packing")
    args = parser.parse_args()

    if args.regions:
        reg_list = [r.strip() for r in args.regions.split(",") if r.strip()]
        files = filter_by_regions(args.source_dir, reg_list)
        print(f"Selected {len(files)} sectors for regions: {', '.join(reg_list)}")
        ok = pack_files(files, args.output_file)
    else:
        ok = pack_directory(args.input_dir, args.output_file)

    if ok and (args.verify or True):
        ok = verify_pak(args.output_file)
    sys.exit(0 if ok else 1)

if __name__ == "__main__":
    main()
