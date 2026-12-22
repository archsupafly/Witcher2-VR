"""Patch the installed base_scripts DZIP while preserving its other entries."""
import struct
import json
from pathlib import Path
import sys

source, output, catalog = map(Path, sys.argv[1:])
archive = source.read_bytes()
magic, version, count, header_flags, table, original_hash = struct.unpack_from("<4sIIIQQ", archive)
original_table = table
entries = []
assert (magic, version) == (b"DZIP", 2)
wanted = b"game\\player\\player.ws"
player = None
for _ in range(count):
    length, = struct.unpack_from("<H", archive, table)
    name = archive[table+2:table+2+length].rstrip(b"\0")
    table += 2+length
    mtime, size, offset, packed = struct.unpack_from("<QQQQ", archive, table)
    table += 32
    entries.append((name, (mtime, size, offset, packed)))
    if name.lower().replace(b"/", b"\\") == wanted:
        player = (name, mtime, size, archive[offset:offset+packed])
assert player, "Player script is missing"

def entry_hash(items):
    value = 0xffffffff
    for entry_name, fields in items:
        for item in (*entry_name, len(entry_name), *fields):
            value = ((value ^ item)*0x100000001b3) & 0xffffffffffffffff
    return value

assert entry_hash(entries) == original_hash, "Unexpected source archive table hash"
name, mtime, size, packed = player

def decode_lzf(block):
    i, out = 0, bytearray()
    while i < len(block):
        code = block[i]
        i += 1
        if code < 32:
            out.extend(block[i:i+code+1])
            i += code+1
            continue
        run = code >> 5
        if run == 7:
            run += block[i]
            i += 1
        back = ((code & 31) << 8) + block[i] + 1
        i += 1
        for _ in range(run+2):
            out.append(out[-back])
    return out

blocks = (size+65535)//65536
offsets = (*struct.unpack_from(f"<{blocks}I", packed), len(packed))
original = b"".join(decode_lzf(packed[a:b]) for a, b in zip(offsets, offsets[1:]))
assert len(original) == size
encoding = "utf-16" if original[:2] in (b"\xff\xfe", b"\xfe\xff") else "latin-1"
body = original.decode(encoding)
start = "\tevent OnSpawned( spawnData : SEntitySpawnData )"
attach = "\t\tsuper.OnSpawned( spawnData );"
timer = "\t\tAddTimer( 'W2VRTrackedSword', 0.016f, true );"
assert body.count(start) == body.count(attach) == 1
eol = "\r\n" if "\r\n" in body else "\n"
old = "\ttimer function W2VRTrackedSword( timeDelta : float )"
if old in body:
    assert body.count(old) == body.count(timer) == 1
    begin, end = body.index(old), body.index(start)
    assert begin < end
    body = body[:begin]+body[end:]
    body = body.replace(eol+timer, "", 1)
patch = Path(__file__).with_name("tracked_sword.ws").read_text(encoding="utf-8").strip("\n")
# The same IDs select the packaged hand and sword meshes in the OpenXR host.
mapping = []
literal_checks = []
for line in catalog.read_text(encoding="utf-8").splitlines():
    _, index, item, _ = line.split("\t")
    if "'" in item or "\\" in item:
        quoted = json.dumps(item, ensure_ascii=False)
        literal_checks.append(f"\t\tif( NameToString(item) == {quoted} ) return {int(index)};\n")
    else:
        mapping.append(f"\t\t\tcase '{item}': return {int(index)};")
patch += ("\n\n\tfunction W2VRAssetId( item : name ) : int\n\t{\n"+"".join(literal_checks)+
          "\t\tswitch( item )\n\t\t{\n"+"\n".join(mapping)+
          "\n\t\t}\n\t\treturn 0;\n\t}")
eol = "\r\n" if "\r\n" in body else "\n"
body = body.replace(start, patch.replace("\n", eol)+eol+eol+start)
body = body.replace(attach, attach+eol+timer)
data = body.encode(encoding)
pieces = []
for pos in range(0, len(data), 65536):
    block = data[pos:pos+65536]
    chunks = [block[n:n+32] for n in range(0, len(block), 32)]
    piece = b"".join(bytes([len(c)-1])+c for c in chunks)
    assert decode_lzf(piece) == block
    pieces.append(piece)
offsets = []
offset = len(pieces)*4
for piece in pieces:
    offsets.append(offset)
    offset += len(piece)
packed = struct.pack(f"<{len(offsets)}I", *offsets)+b"".join(pieces)
fields = (mtime, len(data), original_table, len(packed))
updated = [(n, fields if n.lower().replace(b"/", b"\\") == wanted else f) for n, f in entries]
assert sum(a != b for a, b in zip(entries, updated)) >= 1
table_data = b"".join(struct.pack("<H", len(n)+1)+n+b"\0"+struct.pack("<QQQQ", *f)
                      for n, f in updated)
header = struct.pack("<4sIIIQQ", b"DZIP", 2, count, header_flags,
                     original_table+len(packed), entry_hash(updated))
output.parent.mkdir(parents=True, exist_ok=True)
output.write_bytes(header+archive[32:original_table]+packed+table_data)
print(f"{name.decode()} patched from {len(original)} to {len(data)} bytes in a {count}-entry archive")
