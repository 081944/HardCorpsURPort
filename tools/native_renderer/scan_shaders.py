"""Collect HCU shader containers using the same identity as d3d_capture.cpp."""
import hashlib
import json
import re
import struct
from pathlib import Path

import xxhash
from Crypto.Cipher import AES

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / "build/native/shaders"
XEX_SHA256 = "530EDE8ED5271051A2AB19C077A97FB167E4F30B094C292E8F59D37D0D2069DC"
MAGIC = re.compile(rb"\x10\x2a\x11[\x00\x01]")


def executable_image(xex):
    """Mirror ReXGlue ReadImageBasicCompressed for the pinned executable in memory."""
    if hashlib.sha256(xex).hexdigest().upper() != XEX_SHA256:
        raise ValueError("Unsupported default.xex")
    sdk = ROOT / "third_party/rexglue-sdk-src/src/system/xex_module.cpp"
    source = sdk.read_text(encoding="utf-8")
    table = re.search(r"xe_xex2_retail_key\[16\]\s*=\s*\{([^}]+)", source)
    if not table:
        raise ValueError(f"Unexpected ReXGlue revision at {sdk}")
    key = bytes(int(x, 16) for x in re.findall(r"0x([\da-fA-F]{2})", table[1]))
    header, _, security, count = struct.unpack_from(">4I", xex, 8)
    options = dict(struct.iter_unpack(">II", xex[24:24 + 8 * count]))
    fmt = options[0x3FF]
    size, encryption, compression = struct.unpack_from(">IHH", xex, fmt)
    if (encryption, compression) != (1, 1):
        raise ValueError("Expected basic compression")
    session = AES.new(key, AES.MODE_ECB).decrypt(xex[security + 0x150:security + 0x160])
    aes = AES.new(session, AES.MODE_CBC, bytes(16))
    image = bytearray()
    pos = header
    for length, zeros in struct.iter_unpack(">II", xex[fmt + 8:fmt + size]):
        image.extend(aes.decrypt(xex[pos:pos + length]))
        image.extend(bytes(zeros))
        pos += length
    if pos != len(xex) or not image.startswith(b"MZ"):
        raise ValueError("Invalid executable image")
    return image


def containers(data):
    # XEX stores some containers at unaligned offsets. Ignore coincidental
    # signatures in audio data using the same length checks as Container().
    for match in MAGIC.finditer(data):
        pos = match.start()
        if pos + 16 > len(data):
            continue
        header, body = struct.unpack_from(">II", data, pos + 4)
        end = pos + header + body
        if 16 <= header <= 0x10000 and 0 < body <= 0x100000 and end <= len(data):
            blob = data[pos:end]
            stage = "vs" if blob[3] else "ps"
            yield f"{xxhash.xxh3_64_intdigest(blob):016X}_{stage}", pos, blob


def main():
    out = WORK / "containers"
    out.mkdir(parents=True, exist_ok=True)
    roots = [ROOT / "roms/extracted", *sorted((ROOT / "roms/dlc_extracted").glob("*/"))]
    shaders = {}
    counts = {}
    for root in roots:
        manifest = json.loads((root / "_stfs_manifest.json").read_text(encoding="utf-8-sig"))
        files = manifest["files"]
        if manifest["info"]["title_id"] != "58410A18" or len(files) != manifest["info"]["file_count"]:
            raise ValueError(f"Unexpected package manifest at {root}")
        counts[root.name] = len(files)
        for item in files:
            path = root / item["path"]
            data = path.read_bytes()
            if hashlib.sha256(data).hexdigest().upper() != item["sha256"].upper():
                raise ValueError(f"Asset checksum mismatch at {path}")
            if path.name == "default.xex":
                data = executable_image(data)
            for name, offset, blob in containers(data):
                if name not in shaders:
                    target = out / f"{name}.bin"
                    if target.exists() and target.read_bytes() != blob:
                        raise ValueError(f"Conflicting container at {target}")
                    if not target.exists():
                        target.write_bytes(blob)
                    shaders[name] = []
                shaders[name].append([f"{root.name}/{item['path']}", offset])
    if "A701BE9B6C982017_ps" not in shaders:
        raise ValueError("Missing jungle bright-pass shader from default.xex")
    report = {"files": counts, "shaders": shaders}
    (WORK / "inventory.json").write_text(
        json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(f"Scanned {counts}, found {len(shaders)} unique shaders")


if __name__ == "__main__":
    main()
