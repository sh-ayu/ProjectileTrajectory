"""Builds ProjectileTrajectory.mcmod for LeviLauncher next to the built library."""
import json
import struct
import sys
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

root = Path(__file__).resolve().parents[1]
lib = Path(sys.argv[1]).resolve()
version = json.loads((root.parent / "manifest.json").read_text(encoding="utf-8"))["version"]
manifest = dict(
    type="preload-native",
    name="ProjectileTrajectory",
    author="sh-ayu",
    description="Experimental client-side pearl trajectory preview and ETA for Minecraft 1.26.71.1 ARM64.",
    version=f"{version}-android.1",
    minecraft_versions=["1.26.71.1"],
    entry=lib.name,
    icon="icon.png",
    overwrite_files=["icon.png"],
    overwrite_folders=[],
)


def check_elf(data: bytes) -> None:
    if data[:6] != b"\x7fELF\x02\x01" or data[18:20] != b"\xb7\x00":
        raise ValueError("Expected little-endian ARM64 ELF")
    phoff, = struct.unpack_from("<Q", data, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", data, 0x36)
    loads = 0
    for i in range(phnum):
        p_type, = struct.unpack_from("<I", data, phoff + i * phentsize)
        if p_type != 1:  # PT_LOAD
            continue
        loads += 1
        p_align, = struct.unpack_from("<Q", data, phoff + i * phentsize + 0x30)
        if p_align < 0x4000:
            raise ValueError(f"PT_LOAD alignment 0x{p_align:x} is below 16 KiB")
    if not loads:
        raise ValueError("No PT_LOAD segments")


elf = lib.read_bytes()
check_elf(elf)
entries = {
    "manifest.json": json.dumps(manifest, indent=2).encode(),
    lib.name: elf,
    "icon.png": (root.parent / "assets/icon.png").read_bytes(),
    "modmenu.json": (root.parent / "modmenu.json").read_bytes(),
    "LICENSE": (root.parent / "LICENSE").read_bytes(),
    "THIRD_PARTY_NOTICES.md": (root / "THIRD_PARTY_NOTICES.md").read_bytes(),
}
path = lib.parent / "ProjectileTrajectory.mcmod"
with ZipFile(path, "w", ZIP_DEFLATED) as archive:
    for key, data in entries.items():
        archive.writestr(key, data)
with ZipFile(path) as archive:
    if archive.testzip() or sorted(archive.namelist()) != sorted(entries):
        raise ValueError(path)
    if any(archive.read(key) != data for key, data in entries.items()):
        raise ValueError(path)
print(path)
