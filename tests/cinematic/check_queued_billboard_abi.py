#!/usr/bin/env python3
"""Offline verification of exact queued billboard instruction anchors.

No DLL execution, networking or external dependencies. Pass the directory
containing the exact x64 client/materialsystem/shaderapidx9/shaderapivk binaries.
"""
import argparse
import hashlib
from pathlib import Path
import re
import struct

MODULES = {
    "client": ("client.dll", "b6f45c74805edacf0cf61d965f658158fc22960f66d583ef3a6549eb56696b95"),
    "ms": ("materialsystem.dll", "a58d9afd625cb3b3fe9a3588a8d8192325897c803272075e97600b36383cbd7d"),
    "shader": ("shaderapidx9.dll", "42550472d89798cf18c577763a2fd193576da4bdce48b5f725ffec8991a182da"),
    "shaderVk": ("shaderapivk.dll", "f3facdf489349d5abdf723c35ea93d809111351115f081221a88e89f334e84e3"),
}

class PE:
    def __init__(self, data):
        self.data = data
        if data[:2] != b"MZ":
            raise ValueError("not a DOS/PE image")
        off, = struct.unpack_from("<I", data, 0x3c)
        if data[off:off+4] != b"PE\0\0":
            raise ValueError("invalid PE signature")
        machine, count = struct.unpack_from("<HH", data, off + 4)
        optional_size, = struct.unpack_from("<H", data, off + 20)
        magic, = struct.unpack_from("<H", data, off + 24)
        if machine != 0x8664 or magic != 0x20b:
            raise ValueError("not an x64 PE32+ image")
        self.image_base, = struct.unpack_from("<Q", data, off + 48)
        self.sections = []
        for i in range(count):
            _, virtual_size, rva, size, start = struct.unpack_from(
                "<8sIIII", data, off + 24 + optional_size + 40*i)
            if start + size > len(data):
                raise ValueError("section outside file")
            self.sections.append((rva, size, start))

    def read(self, rva, size):
        for va, count, start in self.sections:
            if va <= rva and rva + size <= va + count:
                pos = start + rva - va
                return self.data[pos:pos+size]
        raise ValueError(f"RVA 0x{rva:x} outside file-backed sections")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binaries", type=Path)
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[2] / "AfxHookSource/MirvCommands.cpp")
    args = parser.parse_args()
    images = {}
    for key, (name, digest) in MODULES.items():
        data = (args.binaries / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise SystemExit(f"{name}: SHA-256 mismatch; not the audited exact build")
        images[key] = PE(data)
    source = args.source.read_text(encoding="utf-8-sig")
    body = source.split("Mirv_Tf2_RenderQueuedBillboards(", 1)[1].split("Mirv_Tf2_RenderNativeParticles(", 1)[0]
    pattern = r"(?:guardedMatch|SurfaceMatch)\((client|ms|shader|shaderVk),\s*(0x[0-9a-fA-F]+),\s*\{([^}]+)\}\)"
    matches = list(re.finditer(pattern, body))
    # Audit the material dictionary and capture-time sprite selector as well.
    material_body = source.split("bool SceneParticleLoadedMaterials(",1)[1].split("// The exact C_SimpleEmitter",1)[0]
    matches += list(re.finditer(pattern, material_body))
    capture_body = source.split("const bool spriteContract=",1)[1].split("if(spriteContract)",1)[0]
    capture_pattern = r"match\((0x[0-9a-fA-F]+),\s*\{([^}]+)\}\)"
    for match in re.finditer(capture_pattern, capture_body):
        address, values = match.groups()
        # Convert to the same module-qualified match shape used below.
        matches.extend(re.finditer(pattern, f"SurfaceMatch(client,{address},{{{values}}})"))
    if len(matches) < 30:
        raise SystemExit("Too few anchors recognized; update parser for changed source")
    failures = 0
    for match in matches:
        module, address, values = match.groups()
        address = int(address, 16)
        expected = bytes(int(value.strip(), 0) for value in values.split(",") if value.strip())
        actual = images[module].read(address, len(expected))
        if actual != expected:
            failures += 1
            print(f"{MODULES[module][0]}+0x{address:x}: expected {expected.hex(' ')}, found {actual.hex(' ')}")
    print(f"{len(matches)-failures}/{len(matches)} instruction anchors match exact DLLs.")
    # Check the three native shader interface slots as well as their code.
    tables = {
        "shader": (0x7cce8, (0x17250, 0x25dd0, 0x1b940)),
        "shaderVk": (0x79c68, (0x17200, 0x25d60, 0x1b8f0)),
    }
    slot_failures = 0
    for module, (table, targets) in tables.items():
        for slot, target in zip((0x6d8, 0x820, 0x590), targets):
            actual, = struct.unpack("<Q", images[module].read(table + slot, 8))
            if actual != images[module].image_base + target:
                slot_failures += 1
                print(f"{MODULES[module][0]}: vtable slot +0x{slot:x} mismatch")
    print(f"{6-slot_failures}/6 shader interface slots match exact DLLs.")
    # Full-body native particle draw-list verification, not just prologues.
    native_body = source.split("static bool SceneNativeListFunctions(",1)[1].split("static bool SceneNativeRotationEvaluate(",1)[0]
    regions = re.findall(r"\{(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+)ULL\}", native_body)
    if len(regions) != 13:
        raise SystemExit("Native draw-list audit expects six code regions and seven constants")
    native_failures = 0
    for rva, size, expected in regions:
        actual = 14695981039346656037
        for byte in images["client"].read(int(rva,16), int(size,16)):
            actual = ((actual ^ byte) * 1099511628211) & ((1 << 64) - 1)
        if actual != int(expected,16):
            native_failures += 1
            print(f"client.dll+{rva}: native draw-list hash mismatch")
    print(f"{len(regions)-native_failures}/{len(regions)} full native draw-list regions match.")
    rotation_body = source.split("static bool SceneNativeRotationFunctions(",1)[1].split("bool SceneParticleLoadedMaterials(",1)[0]
    rotation_regions = re.findall(r"\{(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+)ULL\}", rotation_body)
    if len(rotation_regions) != 4:
        raise SystemExit("Native rotation audit expects four code/data regions")
    rotation_failures = 0
    for rva, size, expected in rotation_regions:
        actual = 14695981039346656037
        for byte in images["client"].read(int(rva,16), int(size,16)):
            actual = ((actual ^ byte) * 1099511628211) & ((1 << 64) - 1)
        if actual != int(expected,16):
            rotation_failures += 1
            print(f"client.dll+{rva}: native rotation hash mismatch")
    print(f"{len(rotation_regions)-rotation_failures}/{len(rotation_regions)} native rotation regions match.")
    # The opt-in native sprite producer also verifies the original CPU and
    # shader-expanded operator bodies, draw-list wrapper, native enable
    # check and material-variable/clip-matrix queue functions.
    detached_regions = re.findall(r"hashMatches\((client|ms),(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+)ULL\)", body)
    if len(detached_regions) != 12:
        raise SystemExit("Native detached sprite audit expects twelve code regions")
    detached_failures = 0
    for module, rva, size, expected in detached_regions:
        actual = 14695981039346656037
        for byte in images[module].read(int(rva,16), int(size,16)):
            actual = ((actual ^ byte) * 1099511628211) & ((1 << 64) - 1)
        if actual != int(expected,16):
            detached_failures += 1
            print(f"{MODULES[module][0]}+{rva}: detached sprite operator hash mismatch")
    print(f"{len(detached_regions)-detached_failures}/{len(detached_regions)} native detached sprite regions match.")
    return int(bool(failures or slot_failures or native_failures or rotation_failures or detached_failures))

if __name__ == "__main__":
    raise SystemExit(main())
