"""Prepare first-person assets from the user's installed Witcher 2 archives."""
import math
from pathlib import Path, PurePosixPath
import re
import struct
import sys

out = Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
u16 = lambda b, p: struct.unpack_from("<H", b, p)[0]
u32 = lambda b, p: struct.unpack_from("<I", b, p)[0]
f32 = lambda b, p: struct.unpack_from("<f", b, p)[0]


def decompress(packed, size):
    count = (size+65535)//65536
    offsets = (*struct.unpack_from(f"<{count}I", packed), len(packed))
    out = bytearray()
    for pos, end in zip(offsets, offsets[1:]):
        while pos < end:
            code = packed[pos]
            pos += 1
            if code < 32:
                out.extend(packed[pos:pos+code+1])
                pos += code+1
            else:
                run = code >> 5
                if run == 7:
                    run += packed[pos]
                    pos += 1
                back = ((code & 31) << 8) + packed[pos] + 1
                pos += 1
                for _ in range(run+2):
                    out.append(out[-back])
    if len(out) != size:
        raise ValueError("Truncated DZIP data")
    return out


class Depot:
    def __init__(self, folder):
        self.entries = {}
        for path in sorted(folder.glob("*.dzip")):
            with path.open("rb") as f:
                sig, version, count, _, table, _ = struct.unpack("<4sIIIQQ", f.read(32))
                if (sig, version) != (b"DZIP", 2):
                    continue
                f.seek(table)
                for _ in range(count):
                    length, = struct.unpack("<H", f.read(2))
                    name = f.read(length).rstrip(b"\0").decode("latin-1").lower().replace("\\", "/")
                    _, size, offset, packed = struct.unpack("<QQQQ", f.read(32))
                    self.entries[name] = path, size, offset, packed

    def read(self, key):
        path, size, offset, packed = self.entries[key]
        with path.open("rb") as f:
            f.seek(offset)
            return decompress(f.read(packed), size)


def cr_string(b, p):
    first = b[p]
    p += 1
    length = first & 63
    if first & 64:
        length += b[p]*64
        p += 1
    if not first & 128 and length:
        raise ValueError("Unexpected wide resource string")
    return bytes(b[p:p+length]).decode("latin-1"), p+length


def resource(b):
    if b[:4] != b"CR2W":
        raise ValueError("Not a resource")
    p = u32(b, 12)
    names = [""]
    for _ in range(u32(b, 16)):
        name, p = cr_string(b, p)
        names.append(name)
    p = u32(b, 20)
    meshes = []
    for _ in range(u32(b, 24)):
        name = names[u16(b, p)]
        size, off = struct.unpack_from("<II", b, p+6)
        link, p = cr_string(b, p+22)
        if name in {"CMesh", "CBitmapTexture"}:
            meshes.append((name, off, off+size, link.lower().replace("\\", "/")))
    return names, meshes


def properties(b, p, end, names):
    values = {}
    while p+10 <= end:
        key, kind = struct.unpack_from("<HH", b, p)
        if not (0 < key < len(names) and 0 < kind < len(names)):
            break
        length = u32(b, p+6)
        if length < 4 or p+6+length > end:
            raise ValueError("Invalid property length")
        values[names[key]] = (names[kind], p+10)
        p += 6+length
    return values, p


def geometry(b, component, names, hand):
    _, start, end, _ = component
    _, p = properties(b, start, end, names)
    lods = []
    if b[p+3] == 5:
        p += 8
        count = b[p]
        p += 1
        for _ in range(count):
            n = b[p]
            p += 1
            lods.append(struct.unpack_from(f"<{n}H", b, p))
            p += 2*n+10
    else:
        p += 8
    # The skinned hand carries inverse bind matrices before the packed mesh.
    limit = min(end-25, p+8192) if hand else p+12
    for q in range(p, limit):
        length = u32(b, q)
        sub = q+length
        if not 150 < length < end-q-25:
            continue
        data = q+4
        vert_bytes = u32(b, sub+8)
        count = b[sub+24]
        if not (100 < vert_bytes < length and 0 < count <= 32):
            continue
        index_base = data+vert_bytes
        ptr = sub+25
        parts = []
        for k in range(count):
            if ptr+22 > end:
                break
            kind, vstart, istart, nv, ni, bones = struct.unpack_from("<BIIIIb", b, ptr)
            ptr += 22+2*max(0, bones)
            stride = {0:36, 1:44, 6:44}.get(kind)
            if not stride or (kind == 1) != hand or not nv or not ni or ni % 3:
                break
            if (vstart+nv)*stride > vert_bytes or index_base+2*(istart+ni) > sub+4:
                break
            if lods and k not in lods[0]:
                continue
            vv = []
            for j in range(nv):
                off = data+(vstart+j)*stride
                normal = off+(20 if hand else 12)
                uv = off+(28 if hand else 20)
                vv.append((*struct.unpack_from("<3f", b, off),
                           *((b[normal+l]-127)/127 for l in range(3)),
                           *struct.unpack_from("<2f", b, uv)))
            ii = struct.unpack_from(f"<{ni}H", b, index_base+2*istart)
            if max(ii) >= nv or not all(math.isfinite(x) for v in vv for x in v):
                break
            parts.append((vv, ii))
        else:
            vertices, indices = [], []
            for vv, ii in parts:
                indices.extend(len(vertices)+i for i in ii)
                vertices.extend(vv)
            if vertices:
                return vertices, indices
    raise ValueError("Unsupported mesh buffers")


def texture(depot, path):
    b = depot.read(path)
    names, meshes = resource(b)
    _, start, end, _ = next(m for m in meshes if m[0] == "CBitmapTexture")
    props, _ = properties(b, start, end, names)
    width, height = (u32(b, props[a][1]) for a in ("width", "height"))
    compression = names[u16(b, props["compression"][1])]
    block_size = {"TCM_DXTNoAlpha":8,"TCM_DXTAlpha":16}.get(compression)
    if block_size is None:
        raise ValueError(f"Unsupported diffuse format {compression}")
    data = props["importFile"][1]-10
    data += u32(b, data+6)+6
    payload_size = width*height*block_size//16
    pixels = b[data+27:data+27+payload_size]
    if not width or not height or width % 4 or height % 4 or len(pixels) != payload_size:
        raise ValueError("Invalid block-compressed texture")
    if block_size == 16:
        # The opaque equipment pass uses the colour block from each BC3 block.
        rgb = bytearray()
        for i in range(8,len(pixels),16):
            c0,c1,selectors = struct.unpack_from("<HHI", pixels, i)
            if c0 < c1:
                c0,c1,selectors = c1,c0,selectors^0x55555555
            elif c0 == c1:
                selectors = 0
            rgb.extend(struct.pack("<HHI",c0,c1,selectors))
        pixels = bytes(rgb)
    return width, height, pixels


def write_mesh(path, vertices, indices, tex, cut=(0, 0)):
    w, h, pixels = tex
    if not 0 < len(vertices) <= 65535 or not indices:
        raise ValueError("Too many vertices or empty mesh")
    path.write_bytes(struct.pack("<5I2f",len(vertices),len(indices),w,h,0x33535732,*cut)
                     +b"".join(struct.pack("<8f",*v) for v in vertices)
                     +struct.pack(f"<{len(indices)}H",*indices)+pixels)


def hand_part(vertices, indices, side, gripping):
    selected, ii, remap = [], [], {}
    angle = math.radians(29 if gripping else 0)
    c, s = math.cos(angle), math.sin(angle)
    for i in range(0, len(indices), 3):
        face = indices[i:i+3]
        if any(side*vertices[j][0] < 0 for j in face):
            continue
        for j in face:
            if j not in remap:
                x,y,z,nx,ny,nz,u,v = vertices[j]
                # Align the palm to the Touch grip. In the held pose, curl the
                # part beyond the knuckles and turn the palm across the handle.
                # Reversing X compensates for swapping the forward and up axes.
                across = side*.612 - x
                nx = -nx
                forward = -y-.214
                up = z-1.306
                nf, nu = -ny, nz
                if gripping:
                    curl = min(1.15, max(0., (forward-.028)*18.))
                    cv, sv = math.cos(curl), math.sin(curl)
                    forward, up = .028+(forward-.028)*cv+up*sv, up*cv-(forward-.028)*sv
                    nf, nu = nf*cv+nu*sv, nu*cv-nf*sv
                across, up = c*across-s*up, s*across+c*up
                nx, nu = c*nx-s*nu, s*nx+c*nu
                if gripping:
                    cy, sy = .5, -.8660254
                    across, forward = cy*across+sy*forward+.018, cy*forward-sy*across+.016
                    nx, nf = cy*nx+sy*nf, cy*nf-sy*nx
                remap[j] = len(selected)
                selected.append((across, -up, forward, nx,-nu,nf,u,v))
            ii.append(remap[j])
    return selected, ii


def asset_from_template(depot, template, hand=False):
    b = depot.read(template)
    names, objects = resource(b)
    obj = next(m for m in objects if m[0]=="CMesh" and "rune" not in m[3])
    vertices, indices = geometry(b, obj, names, hand)
    # Use the primary diffuse from the same material family as the mesh.
    root = obj[3].rsplit("/", 1)[0]+"/"
    refs = [m.decode("ascii").replace("\\","/") for m in
            re.findall(rb"(?:characters|items)\\[a-zA-Z0-9_\\-]+\.xbm",b)]
    diffuse = [x.lower() for x in refs if not x.lower().endswith(("_n.xbm","_s.xbm","_m.xbm"))
               and x.lower() in depot.entries]
    path = next((x for x in diffuse if x.startswith(root)), None)
    if path is None and not hand:
        # Some Geralt-specific meshes reference the NPC weapon's material folder.
        path = next((x for x in diffuse if x.startswith(("items/weapons/","items/work/"))), None)
        if path is None:
            path = next((x for x in diffuse if "/common/textures/" not in x), None)
    if path is None:
        raise ValueError("Diffuse texture missing")
    return vertices, indices, texture(depot, path.lower())


depot = Depot(Path(sys.argv[1]))
club_templates = {f'geralt_secondary__club_{i}' for i in range(1,4)}
templates = {}
for key in depot.entries:
    if key.endswith(".w2ent"):
        name = PurePosixPath(key).stem
        current = templates.get(name)
        if current is None or key.startswith(("items/","characters/player/")):
            templates[name] = key
item_templates = {}
for k in depot.entries:
    if not re.search(r"/def_item_[^/]*\.xml$", k):
        continue
    xml = depot.read(k)
    xml = xml.decode("utf-16" if xml[:2] in (b"\xff\xfe",b"\xfe\xff") else "latin-1")
    for m in re.finditer(r"<item\s+([^>]+)>", xml):
        attrs = dict(re.findall(r'(\w+)\s*=\s*"([^"]*)"', m[1]))
        template = attrs.get("equip_template","").lower()
        if (template in templates and attrs.get("name") and
            attrs.get("category") in ("steelsword","silversword","gloves")):
            item_templates[attrs["name"]] = template
item_templates["default_geralt_gloves"] = "00_naked_hands"
catalog = {}
# Keep original glove, sword and club IDs so existing assets remain compatible.
def asset_order(name):
    secondary = "/geralt_secondary_wepons/" in templates[name]
    legacy = (("/geralt_gloves/" in templates[name] and name != "00_tortured_hands") or
              ("/geralt_swords/" in templates[name] and bool(re.match(r"^(?:steel|silver)_",name))))
    return (0 if legacy else 1 if name in club_templates else 2 if secondary else 3, name)


for name in sorted(set(item_templates.values()), key=asset_order):
    hand = "/geralt_gloves/" in templates[name]
    club = name in club_templates
    secondary = "/geralt_secondary_wepons/" in templates[name]
    try:
        vertices, indices, tex = asset_from_template(depot,templates[name],hand)
        asset_id = len(catalog)+1
        if hand:
            for label,side,gripping in (("left",1,False),("right",-1,False),("grip",-1,True)):
                v,i = hand_part(vertices,indices,side,gripping)
                write_mesh(out/f"{asset_id}_{label}.mesh",v,i,tex)
        else:
            # Model-space Z runs along the blade or shaft.
            lo,hi = min(v[2] for v in vertices),max(v[2] for v in vertices)
            if -lo > 2*hi:
                # Some secondary templates, including the broom, face along -Z.
                vertices = [(-x,y,-z,-nx,ny,-nz,u,v) for x,y,z,nx,ny,nz,u,v in vertices]
                lo,hi = -hi,-lo
            if not (-1.3 < lo < 0.15 and 0.18 < hi < 2.0):
                raise ValueError(f"Unsupported weapon axes ({lo:.2f}, {hi:.2f})")
            guard = [(abs(v[0]),v[2]) for v in vertices if .015 <= v[2] <= .20]
            half_width = max((w for w,_ in guard), default=0.)
            edge = max((z for w,z in guard if w >= .8*half_width), default=.095)
            cutting_start = min(.17,max(.045,edge+.012))
            # Edged weapons cut from the guard. Other weapons strike with
            # the outer part of the visible model.
            edged = re.search(r"^(?:steel|silver)_|sword|sabre|messer|twohanded|zweihander|dagger|falchion|flamberg",name)
            cut = (cutting_start if edged else hi*.45, hi)
            write_mesh(out/f"{asset_id}_sword.mesh",vertices,indices,tex,cut)
        catalog[name] = asset_id, "hand" if hand else "club" if club else "secondary" if secondary else "sword"
    except (ValueError, KeyError, StopIteration, struct.error, IndexError) as e:
        print(f"Skipped {name}: {e}")

assert "00_naked_hands" in catalog, "Bare hands could not be prepared"
assert item_templates.get("W_Club01") in catalog, "The dungeon club could not be prepared"
assert sum(v[1]=="sword" for v in catalog.values()) >= 2, "Need at least two equipped sword models"
rows = []
for item, model in sorted(item_templates.items()):
    if model in catalog:
        index, kind = catalog[model]
        rows.append(f"{kind}\t{index}\t{item}\t{model}")
(out/"catalog.tsv").write_text("\n".join(rows)+"\n",encoding="utf-8")
print(f"{sum(v[1]=='hand' for v in catalog.values())} Geralt hand models, "
      f"{sum(v[1]=='sword' for v in catalog.values())} sword models, "
      f"{sum(v[1] in ('club','secondary') for v in catalog.values())} secondary weapons, {len(rows)} item mappings")
