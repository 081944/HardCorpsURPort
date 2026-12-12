"""Validate an HCF2 capture and enumerate native-renderer feature coverage.

Captured resources and shaders contain game data; keep output under build/.
"""
import argparse
import collections
import json
from pathlib import Path
import struct

def chunks(path):
    with Path(path).open('rb') as f:
        if f.read(4) != b'HCF2':
            raise ValueError('not HCF2')
        ended = False
        while raw := f.read(8):
            if ended or len(raw) != 8:
                raise ValueError('trailing or truncated chunk')
            tag, size = struct.unpack('<4sI', raw)
            if size > 512 << 20:
                raise ValueError('oversized chunk')
            data = f.read(size)
            if len(data) != size:
                raise ValueError(f'truncated {tag!r}')
            yield tag.decode('ascii'), data
            ended = tag == b'END '
        if not ended:
            raise ValueError('missing END: incomplete capture')

def u32(data, offset=0):
    return struct.unpack_from('<I', data, offset)[0]

def be32(data, offset=0):
    return struct.unpack_from('>I', data, offset)[0]

def command(data):
    seq, source, entry, device = struct.unpack_from('<4I', data)
    regs = struct.unpack_from('<8I', data, 16)
    stack = struct.unpack_from('<9I', data, 48)
    f1, f2 = struct.unpack_from('<2d', data, 84)
    vs, ps = struct.unpack_from('<2Q', data, 100)
    ib, ibflags, ibaddr, decl, declsize, statesize = struct.unpack_from('<6I', data, 116)
    state = data[140:140+statesize]
    if len(state) != statesize or statesize != 0x3700-0x480:
        raise ValueError('invalid state block')
    end = 140+statesize
    decldata = data[end:end+declsize]
    end += declsize
    pointers = []
    for _ in range(6):
        size = u32(data, end)
        end += 4
        pointers.append(data[end:end+size])
        end += size
    if end != len(data):
        raise ValueError('invalid command payload')
    return dict(seq=seq, source=source, entry=entry, device=device, regs=regs, stack=stack,
                f1=f1, f2=f2, vs=vs, ps=ps, ib=ib, ibflags=ibflags, ibaddr=ibaddr,
                decl=decl, decldata=decldata, state=state, pointers=pointers)

def main():
    p = argparse.ArgumentParser(__doc__)
    p.add_argument('capture')
    p.add_argument('--output', required=True)
    p.add_argument('--shaders')
    args = p.parse_args()
    counts, primitives, strides, pairs, formats, layouts, rts = (collections.Counter() for _ in range(7))
    unique_shaders = set()
    memory_bytes = 0
    draw_count = 0
    commands = []
    for tag, data in chunks(args.capture):
        counts[tag] += 1
        if tag == 'HEAD':
            if struct.unpack('<IIIQ', data)[:3] != (2, 0x480, 0x3700):
                raise ValueError('unsupported header')
        elif tag == 'MEM ':
            pa, size = struct.unpack_from('<2I', data)
            if size != len(data)-8 or pa+size > 0x20000000:
                raise ValueError('invalid physical range')
            memory_bytes += size
        elif tag == 'SHDR':
            h, vertex, size = struct.unpack_from('<QII', data)
            if size != len(data)-16:
                raise ValueError('invalid shader size')
            unique_shaders.add(f'{h:016X}_{"vs" if vertex else "ps"}')
            if args.shaders:
                d = Path(args.shaders)
                d.mkdir(parents=True, exist_ok=True)
                (d/f'{h:016X}_{"vs" if vertex else "ps"}.bin').write_bytes(data[16:])
        elif tag in ('DRAW', 'CLER', 'RSLV', 'FLUS'):
            d = command(data)
            if d['seq'] != len(commands):
                raise ValueError('command sequence gap')
            commands.append({k:v for k,v in d.items() if k not in ('state','decldata','pointers')})
            state = d['state']
            rts[f'{be32(state,0x2880-0x480):08X}/{be32(state,0x2884-0x480):08X}'] += 1
            if tag != 'DRAW':
                continue
            draw_count += 1
            primitives[d['regs'][1]] += 1
            strides[state[12704-0x480]*4] += 1
            pairs[f'{d["vs"]:016X}/{d["ps"]:016X}'] += 1
            if d['decldata']:
                decldata = d['decldata']
                count = be32(decldata,24)
                layout = [struct.unpack_from('>HHIBBH',decldata,52+i*12) for i in range(count)]
                layouts[str(layout)] += 1
            for t in range(32):
                fetch = state[t*24:t*24+24]
                if be32(fetch)&3 == 2:
                    formats[f'{be32(fetch,4)&63}/{(be32(fetch,20)>>9)&3}'] += 1
        elif tag == 'END ':
            records, rejected, unknown = struct.unpack('<3I', data)
            if records != len(commands):
                raise ValueError('footer count mismatch')
    report = dict(capture=str(Path(args.capture).resolve()), chunks=dict(counts), draws=draw_count,
                  memory_bytes=memory_bytes, records=records, rejected_ranges=rejected,
                  unknown_shader_draws=unknown, primitives=dict(primitives), strides=dict(strides),
                  shader_pairs=dict(pairs), texture_format_dimension=dict(formats),
                  vertex_layouts=dict(layouts), targets=dict(rts), shaders=sorted(unique_shaders), commands=commands)
    Path(args.output).write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({k:v for k,v in report.items() if k not in ('commands','shaders')},indent=2))

if __name__ == '__main__':
    main()
