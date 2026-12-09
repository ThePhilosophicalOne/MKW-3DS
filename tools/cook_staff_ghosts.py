#!/usr/bin/env python3
"""Staff ghosts: checks the disc's 64 Time Trial staff ghosts and lists them.

The files are extracted unchanged by tools/extract_disc.py --prefix Race/TimeAttack/
into data/extracted/Race/TimeAttack/ghost1/ghost1_comp_NN.rkg (normal staff ghosts,
RKG type 0x25) and ghost2/ghost2_comp_NN.rkg (expert staff ghosts, type 0x26).
NN is the save slot: ResourceManager::loadStaffGhostAsync (PAL 0x805427BC) formats
the name with getSlotForCourseId(course), table PAL 0x808911C0 (SLOT_COURSE below,
also src/save_store.cpp SlotCourse). tools/package_sd.py copies the files to the
SD card as Race/TimeAttack/... and src/time_trial_ghost.cpp reads them there.

Writes sd-card/3ds/mkw-3ds/models/staff-ghosts.json: per file its path, sha256,
course and type (no names or times). Fails when any file is missing or damaged:
bad magic or CRC-32, wrong type, a course that does not match its slot, or an
input section that does not expand (Yaz1) within the 0x2774 bytes retail holds.
"""
import argparse, hashlib, json, struct, sys, zlib
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
SLOT_COURSE = [0x08, 0x01, 0x02, 0x04, 0x00, 0x05, 0x06, 0x07, 0x09, 0x0F, 0x03, 0x0B, 0x0A, 0x0E, 0x0C, 0x0D,
               0x1F, 0x19, 0x18, 0x1E, 0x1B, 0x1A, 0x1D, 0x1C, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17]
HEADER, INPUT_CAPACITY, RKG_SIZE = 0x88, 0x2774, 0x2800


def fail(what):
    raise SystemExit('cook_staff_ghosts: ' + what)


def yaz1_size(src):
    """Decodes a Yaz1 stream; returns the expanded size (the data is not kept)."""
    if len(src) < 16 or src[:4] != b'Yaz1': return None
    size = struct.unpack_from('>I', src, 4)[0]
    out = bytearray(); s = 16
    while len(out) < size:
        if s >= len(src): return None
        code = src[s]; s += 1
        for bit in range(8):
            if len(out) >= size: break
            if code & (0x80 >> bit):
                if s >= len(src): return None
                out.append(src[s]); s += 1
            else:
                if s + 1 >= len(src): return None
                b1, b2 = src[s], src[s + 1]; s += 2
                back = ((b1 & 0xF) << 8 | b2) + 1; n = b1 >> 4
                if n == 0:
                    if s >= len(src): return None
                    n = src[s] + 0x12; s += 1
                else:
                    n += 2
                if back > len(out): return None
                for _ in range(n):
                    if len(out) >= size: break
                    out.append(out[-back])
    return size


def check(path, group, slot):
    d = path.read_bytes()
    name = path.relative_to(path.parents[3]).as_posix()
    if len(d) < HEADER + 8 or d[:4] != b'RKGD': fail(name + ': not an RKG')
    if struct.unpack_from('>I', d, len(d) - 4)[0] != zlib.crc32(d[:-4]) & 0xFFFFFFFF: fail(name + ': CRC-32 mismatch')
    a, b, c = struct.unpack_from('>III', d, 4)
    course, kind = a >> 2 & 0x3F, c >> 18 & 0x7F
    if kind != (0x25 if group == 1 else 0x26): fail(f'{name}: type 0x{kind:02X}')
    if course != SLOT_COURSE[slot]: fail(f'{name}: course 0x{course:02X}, slot {slot} is 0x{SLOT_COURSE[slot]:02X}')
    if b >> 26 >= 36 or (b >> 20 & 0x3F) >= 48: fail(name + ': driver out of range')
    if c >> 27 & 1:
        n = struct.unpack_from('>I', d, HEADER)[0]
        expanded = yaz1_size(d[HEADER + 4:HEADER + 4 + n])
        if expanded is None or expanded > INPUT_CAPACITY: fail(name + ': input section does not expand')
    elif len(d) < RKG_SIZE or (c & 0xFFFF) > INPUT_CAPACITY:
        fail(name + ': input section too long')
    return {'path': name, 'sha256': hashlib.sha256(d).hexdigest(), 'course': course, 'type': kind}


def main():
    a = argparse.ArgumentParser()
    a.add_argument('--extracted', type=Path, default=ROOT / 'data/extracted')
    a.add_argument('--out', type=Path, default=ROOT / 'sd-card/3ds/mkw-3ds/models/staff-ghosts.json')
    args = a.parse_args()
    ghosts = []
    for group in (1, 2):
        for slot in range(32):
            path = args.extracted / f'Race/TimeAttack/ghost{group}/ghost{group}_comp_{slot:02d}.rkg'
            if not path.is_file(): fail('missing ' + path.as_posix() + ' (run tools/extract_disc.py --prefix Race/TimeAttack/)')
            ghosts.append(check(path, group, slot))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps({'version': 1, 'ghosts': ghosts}, indent=1) + '\n')
    print(f'cook_staff_ghosts: {len(ghosts)} staff ghosts checked, {args.out}')


if __name__ == '__main__':
    main()
