"""Extract the local Chariot projectile effects. Read-only with respect to the source ZIP.
Run with Python 3, NumPy, Pillow and the BFRES importer's swizzle.py.
This reader targets the XLNK 0x22 and VFXB 46.4 layout in this particular bundle.
"""
import argparse
import importlib.util
import json
import struct
import zipfile
import zlib
from pathlib import Path

import numpy as np
from PIL import Image

USERS = {
    'BulletSpChariotCannon': ['WpSlshWashTubBullet'],
    'BulletBlastSpChariotCannon': ['WpCmnBombMiddle', 'WpCmnBombOutSide'],
    'WeaponSpChariot': ['SpChariotMzf', 'SpChariotCanonMZF'],
    'CmnBullet': ['WpShtrBullet1Emit', 'WpCmnBulletSplash1Emit', 'WpCmnHit',
                  'CmnFloorSplash1Emit', 'CmnFloorSplashNear1Emit',
                  'CmnFloorSplashDist1Emit', 'CmnWallSplash1Emit'],
}


def check(condition, reason):
    if not condition:
        raise ValueError(reason)


def u(b, pos):
    return struct.unpack_from('<I', b, pos)[0]


def text(b, pos):
    return b[pos:b.index(b'\0', pos)].decode('utf-8')


def sarc(b):
    check(b[:4] == b'SARC', 'Expected a little-endian actor pack')
    count = u(b, 26) & 65535
    data = u(b, 12)
    for i in range(32, 32+16*count, 16):
        name = text(b, 40+16*count+4*(u(b, i+4) & 0xffffff))
        yield name, b[data+u(b, i+8):data+u(b, i+12)]


def byml(b):
    check(b[:2] == b'YB', 'Unexpected BYML byte order')

    def table(o):
        return [text(b, o+u(b, i)) for i in range(o+4, o+4+4*(u(b, o) >> 8), 4)] if o else []

    keys, values = table(u(b, 4)), table(u(b, 8))

    def read(t, p):
        o = u(b, p)
        if t == 0xc1:
            return {keys[u(b, i) & 0xffffff]: read(b[i+3], i+4)
                    for i in range(o+4, o+4+(u(b, o) >> 8)*8, 8)}
        if t == 0xc0:
            n = u(b, o) >> 8
            return [read(b[o+4+i], o+4+((n+3) & ~3)+4*i) for i in range(n)]
        if t == 0xa0:
            return values[o]
        if t == 0xd0:
            return bool(o)
        if t in (0xd1, 0xd2):
            return struct.unpack_from('<i' if t == 0xd1 else '<f', b, p)[0]
        if t == 0xff:
            return None
        check(t == 0xd3, f'Unexpected scalar {t:#x}')
        return o

    return read(b[u(b, 12)], 12)


def links(b):
    """Join user records to effect calls via the two matching event-name references."""
    check(b[:4] == b'XLNK' and u(b, 8) == 34, 'Unexpected effect link version')
    count, strings = u(b, 72), u(b, 88)
    offsets = (96+count*4+7) & ~7
    users = {u(b, 96+i*4): u(b, offsets+i*8) for i in range(count)}
    params = offsets+8*count+u(b, offsets+8*count)
    result = {}
    for user, names in USERS.items():
        start = users[zlib.crc32(user.encode())]
        end = min(k for k in [*users.values(), u(b, 80)] if k > start)
        for i in range(start, end-47, 4):
            # Most records carry two 64-bit relative pointers, at +0 and +32.
            p = params+u(b, i+32)
            if u(b, i+4) or u(b, i+36) or p+16 > u(b, 24):
                continue
            if u(b, p+8) != 0x1000000+u(b, i) or u(b, p+12) >> 24 != 1:
                continue
            name = text(b, strings+(u(b, p+12) & 0xffffff))
            if name in names:
                record = dict(user=user, event=text(b, strings+u(b, i)), call=hex(i),
                              parameters=hex(p), shared=user == 'CmnBullet')
                result.setdefault(name, []).append(record)
        check(all(name in result for name in names), f'Missing links for {user}')
    return result


def chain(b, pos, magic):
    while True:
        check(b[pos:pos+4] == magic, f'Expected {magic} at {pos:#x}')
        yield pos
        step = u(b, pos+12)
        if step == 0xffffffff:
            break
        check(step >= 32, 'Broken VFXB section')
        pos += step


def dictionary(b, pos):
    stop = pos+32+u(b, pos+4)
    pos += 32
    while pos < stop:
        yield pos
        step = u(b, pos+8)
        if not step:
            return
        check(step >= 16, 'Invalid resource record')
        pos += step


def effects(fx, events, dest):
    root = u(fx, 12)
    ptcl = u(fx, root+16)+8
    check(fx[ptcl:ptcl+8] == b'VFXB    ', 'Particle container missing')
    sections = {}
    p = ptcl+64
    while True:
        sections[fx[p:p+4]] = p
        step = u(fx, p+12)
        if step == 0xffffffff:
            break
        check(step >= 32, 'Unexpected top-level VFXB layout')
        p += step
    groups = {text(fx, p+48): p for p in chain(fx, sections[b'ESTA']+32, b'ESET')}
    tex, mesh = sections[b'GRTF'], sections[b'G3PR']
    ids = {u(fx, q): text(fx, q+16) for q in dictionary(fx, tex+32)}
    tex += u(fx, tex+20)
    buf = fx[tex:tex+u(fx, tex+28)]
    check(buf[:4] == b'BNTX' and len(ids) == u(buf, 36), 'BNTX dictionary mismatch')
    order = list(dictionary(fx, mesh+32))
    mesh += u(fx, mesh+20)
    res = fx[mesh:mesh+u(fx, mesh+28)]
    check(res[:4] == b'FRES' and len(order) == u(res, 220) & 65535, 'BFRES dictionary mismatch')
    models = {}
    for j, rec in enumerate(order):
        m = u(res, 40)+120*j
        check(res[m:m+4] == b'FMDL', 'Model order mismatch')
        models[u(fx, rec)] = (text(res, u(res, m+8)+2), m)
    used, images = {}, set()
    for name, routes in list(events.items()):
        p = groups[name]
        block = fx[p:p+u(fx, p+4)]
        (dest/'Emitters'/f'{name}.eset').write_bytes(block)
        emitters = []
        for i in chain(fx, p+u(fx, p+8), b'EMTR'):
            a = i+u(fx, i+20)
            key = u(fx, a+0xc08)
            info = dict(name=text(fx, a+16), data_offset=hex(a-p), model=None, textures={})
            if key != 0xffffffff:
                obj, address = models[key]
                used[obj] = address
                info.update(model=obj, model_id=hex(key))
            for slot in range(6):
                k = u(fx, a+0xd90+slot*32)
                if k != 0xffffffff:
                    info['textures'][slot] = dict(name=ids[k], id=hex(k))
                    images.add(ids[k])
            emitters.append(info)
        check(len(emitters) == u(fx, p+28) == block.count(b'EMTR'), 'Incomplete emitter chain')
        events[name] = dict(routes=routes, source_offset=hex(p), emitters=emitters)
    return res, used, buf, images


def vertex_data(b, model):
    v = u(b, model+32)
    shape = u(b, model+40)
    lod = u(b, shape+24)
    base = u(b, u(b, 176)+8)
    count = u(b, v+80)
    check(b[shape:shape+4] == b'FSHP' and b[v:v+4] == b'FVTX', 'Invalid buffers')
    check(u(b, lod+36) == 3 and u(b, lod+48) == 0, 'Expected triangle list')
    faces = np.frombuffer(b, {1: '<u2', 2: '<u4'}[u(b, lod+40)],
                          u(b, lod+44), base+u(b, lod+32)).reshape(-1, 3)
    check(faces.max() < count, 'Vertex index out of range')
    streams = []
    cursor = base+u(b, v+72)
    for i in range(b[v+77]):
        stride = u(b, u(b, v+56)+16*i)
        size = u(b, u(b, v+48)+16*i)
        check(size == count*stride, 'Stream size mismatch')
        streams.append((cursor, stride))
        cursor = (cursor+size+7) & ~7
    out = {'faces': faces}
    formats = {0x1805: ('<f4', 3), 0x1505: ('<f2', 4), 0x1705: ('<f4', 2),
               0x1905: ('<f4', 4), 0x1205: ('<f2', 2), 0x1201: ('<u2', 2),
               0x901: ('u1', 2), 0xb01: ('u1', 4), 0xb02: ('i1', 4), 0xe02: ('<u4', 1)}
    for j in range(b[v+76]):
        a = u(b, v+8)+16*j
        name = text(b, u(b, a)+2)
        fmt, offset, index = struct.unpack_from('<H2xHH', b, a+8)
        start, stride = streams[index]
        dtype, dim = formats[fmt]
        values = np.ndarray((count, dim), dtype, b, start+offset, (stride, np.dtype(dtype).itemsize))
        if fmt == 0xe02:
            packed = values.astype(np.int64) >> np.array([0, 10, 20])
            values = np.maximum(-1., (((packed+512) & 1023)-512)/511.)
        elif values.dtype.kind in 'ui':
            values = np.maximum(-1., values/np.iinfo(values.dtype).max)
        check(np.isfinite(values).all(), 'Invalid attribute')
        out[name] = values.astype(np.float32)
    return out


def save_mesh(dest, name, arrays, tables):
    vertices = arrays['_p0'][:, :3]
    faces = arrays['faces']
    meta = dict(vertices=len(vertices), triangles=len(faces), attributes=list(arrays)[1:])
    table = name.lower()+'_vsp'
    if table in tables:
        ids = arrays['_u1'][:, 0]
        check(np.all(ids == np.floor(ids)) and ids.min() >= 0 and ids.max() < len(tables[table]),
              'Invalid animation row')
        samples = tables[table][ids.astype(int), :, :3].transpose(1, 0, 2).astype(np.float32)
        check(np.isfinite(samples).all(), 'Invalid position samples')
        arrays['samples'] = samples
        error = abs(samples-vertices).max(axis=(1, 2))
        check(error.min() < .025, 'Animation does not match rest pose')
        meta.update(samples=len(samples), closest_column=int(error.argmin()),
                    max_difference=float(error.min()), vertex_texture=table)
    np.savez_compressed(dest/f'{name}.npz', **arrays)
    with (dest/f'{name}.obj').open('w', encoding='ascii') as f:
        f.write(f'o {name}\n')
        for key, data in [('v', vertices), ('vt', arrays['_u0']), ('vn', arrays['_n0'])]:
            for row in data:
                f.write(key+' '+' '.join(f'{x:.9g}' for x in row)+'\n')
        for face in faces:
            f.write('f '+' '.join(f'{i}/{i}/{i}' for i in face+1)+'\n')
    return meta


def bc4(blocks, signed):
    """Expand one BC4 channel, retaining signed endpoints on normal maps."""
    ends = blocks[:, :2].view('i1' if signed else 'u1').astype(float)
    if signed:
        ends = ends.clip(-127, 127)
    a, b = ends.T
    full = a > b
    ramp = [a, b]
    for i in range(1, 7):
        short = ((5-i)*a+i*b)/5 if i < 5 else (-127 if signed else 0) if i == 5 else (127 if signed else 255)
        ramp.append(np.where(full, ((7-i)*a+i*b)/7, short))
    bits = blocks.copy().view('<u8')[:, 0] >> 16
    ids = (bits[:, None] >> np.arange(0, 48, 3, dtype=np.uint64)) & 7
    out = np.take_along_axis(np.stack(ramp, axis=1), ids.astype(int), axis=1)
    if signed:
        out = (out/127+1)*127.5
    return np.rint(out).astype('u1')


def textures(dest, buf, names, swizzle):
    info, tables = {}, {}
    for i in range(u(buf, 36)):
        p = u(buf, u(buf, 40)+i*8)
        name = text(buf, u(buf, p+96)+2)
        if name not in names:
            continue
        w, h = struct.unpack_from('<II', buf, p+36)
        fmt = u(buf, p+28)
        block, stride = {0x201: (1, 1), 0x1505: (1, 8), 0x1d01: (4, 8),
                         0x1e01: (4, 16), 0x1e02: (4, 16)}[fmt]
        start = u(buf, u(buf, p+112))
        src = buf[start:start+u(buf, p+80)]
        (dest/f'{name}.bin').write_bytes(src)
        pixels = swizzle.deswizzle(w, h, block, block, stride, buf[p+18], buf[p+52] & 7, src)
        channels = list(buf[p+88:p+92])
        info[name] = dict(width=w, height=h, format=hex(fmt), channels=channels,
                          tile_mode=buf[p+18], block_height_log2=buf[p+52] & 7,
                          mip_offsets=[u(buf, u(buf, p+112)+8*j)-start
                                       for j in range(struct.unpack_from('<H', buf, p+22)[0])])
        if fmt == 0x1505:
            tables[name] = np.frombuffer(pixels, '<f2', w*h*4).reshape(h, w, 4)
            np.save(dest/f'{name}.npy', tables[name])
            continue
        if block == 1:
            raw = np.frombuffer(pixels, 'u1', w*h).reshape(h, w, 1)
        else:
            bw, bh = (w+3)//4, (h+3)//4
            blocks = np.frombuffer(pixels, 'u1', bw*bh*stride).reshape(-1, stride)
            components = []
            for j in range(0, stride, 8):
                matrix = bc4(blocks[:, j:j+8], fmt == 0x1e02).reshape(bh, bw, 4, 4)
                components.append(matrix.transpose(0, 2, 1, 3).reshape(bh*4, bw*4)[:h, :w])
            raw = np.stack(components, axis=2)
        if raw.shape[2] == 1:
            result = raw[:, :, 0]
        elif fmt == 0x1e02:
            # Preserve signed RG as biased bytes. Reconstruct positive Z for viewing.
            rg = raw.astype(float)/127.5-1
            blue = np.sqrt(np.maximum(0, 1-(rg**2).sum(axis=2)))
            result = np.dstack((raw, np.rint(127.5+127.5*blue).astype('u1')))
        else:
            check(channels == [2, 2, 2, 3], 'Unexpected BC5 component selectors')
            result = raw  # grayscale plus alpha
        Image.fromarray(result).save(dest/f'{name}.png')
    check(names == set(info), 'Some BNTX entries were missing')
    return info, tables


def save_json(path, obj):
    path.write_text(json.dumps(obj, ensure_ascii=False, indent=2, allow_nan=False)+'\n', encoding='utf-8')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('archive', type=Path)
    ap.add_argument('destination', type=Path)
    ap.add_argument('--swizzle', type=Path,
                    default=Path('build/crab/io_scene_bfres/bntx/pixelfmt/swizzle.py'))
    args = ap.parse_args()
    spec = importlib.util.spec_from_file_location('swizzle', args.swizzle)
    swizzle = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(swizzle)
    dest = args.destination
    check(not dest.exists() or not any(dest.iterdir()), 'Choose an empty output folder')
    for d in ['Emitters', 'Meshes', 'Textures', 'Actors']:
        (dest/d).mkdir(exist_ok=True, parents=True)
    with zipfile.ZipFile(args.archive) as z:
        for actor in ['BulletSpChariotShooter', 'BulletSpChariotCannon',
                      'BulletBlastSpChariotCannon', 'BulletSpChariotBody']:
            pack = z.read('1/Pack/Actor/'+actor+'.pack')
            save_json(dest/'Actors'/(actor+'.json'), {n: byml(d) for n, d in sarc(pack)})
        params = {}
        for path in ['1/Pack/Params.pack', '1/Pack/Bootup.Nin_NX_NVN.pack']:
            for n, d in sarc(z.read(path)):
                stem = n.split('/')[-1].split('.')[0]
                if (n.startswith('Component/GameParameterTable/') and stem in {
                        'WeaponSpChariot', 'BulletShooterBase', 'BulletSpChariotShooter',
                        'BulletSpChariotCannon', 'BulletSpChariotBody', 'BulletBlast'}) or (
                        n.startswith('Actor/BulletParent.')):
                    params[n] = byml(d)
        settings = byml(z.read('1/RSDB/BulletSettingInfo.Product.c00.rstbl.byml'))
        params['BulletSettingInfo'] = [row for row in settings if 'Chariot' in row['__RowId']]
        save_json(dest/'Actors'/'SharedParameters.json', params)
        events = links(z.read('1/ELink2/elink2.Product.c00.belnk'))
        res, used, buf, images = effects(z.read('1/Effect/static.Nin_NX_NVN.esetb.byml'), events, dest)
    info, tables = textures(dest/'Textures', buf, images, swizzle)
    meshes = {n: save_mesh(dest/'Meshes', n, vertex_data(res, m), tables) for n, m in used.items()}
    save_json(dest/'Manifest.json', dict(effects=events, meshes=meshes, textures=info))
    print(len(events), 'effects,', sum(len(g['emitters']) for g in events.values()),
          'emitters,', len(meshes), 'meshes,', len(info), 'textures')


if __name__ == '__main__':
    main()
