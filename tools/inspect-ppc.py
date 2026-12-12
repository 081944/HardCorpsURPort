"""Print guest instruction comments from selected generated ReXGlue functions."""
import argparse
from pathlib import Path
import re

p = argparse.ArgumentParser()
p.add_argument('addresses', nargs='+')
p.add_argument('--root', default='generated/android')
args = p.parse_args()
wanted = {int(a.removeprefix('sub_'), 16) for a in args.addresses}
for path in Path(args.root).glob('*.cpp'):
    enabled = False
    for line in path.read_text(encoding='utf-8-sig').splitlines():
        m = re.match(r'DEFINE_REX_FUNC\(sub_([0-9A-Fa-f]+)\)', line)
        if m:
            enabled = int(m[1], 16) in wanted
            if enabled:
                print(f'\n{path.name}: sub_{m[1]}')
        elif enabled and (line.startswith('\t// ') or line.startswith('loc_')):
            print(line.strip().removeprefix('// '))
