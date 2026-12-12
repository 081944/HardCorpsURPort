"""Compare instruction comments in local ReXGlue outputs; candidates are NOT verified hooks."""
import argparse
import collections
import json
import pathlib
import re

def functions(root):
    result = {}
    for path in pathlib.Path(root).glob('*.cpp'):
        current, instructions = None, []
        for line in path.read_text(encoding='utf-8-sig').splitlines():
            match = re.match(r'DEFINE_REX_FUNC\(sub_([0-9A-Fa-f]+)\)', line)
            if match:
                if current is not None:
                    result[current] = instructions
                current, instructions = int(match[1], 16), []
            elif current is not None and line.startswith('\t// '):
                insn = line[4:].strip()
                insn = re.sub(r'0x[0-9a-fA-F]+|loc_[0-9a-fA-F]+', 'TARGET', insn)
                insn = re.sub(r'(lis r\d+,)-3[23]\d{3}', r'\1GLOBAL', insn)
                instructions.append(insn)
        if current is not None:
            result[current] = instructions
    return result

def features(insns):
    return collections.Counter(tuple(insns[i:i + 3]) for i in range(len(insns) - 2))

def main():
    p = argparse.ArgumentParser()
    p.add_argument('--reference', required=True)
    p.add_argument('--target', default='generated/android')
    p.add_argument('--output', required=True)
    args = p.parse_args()
    target = functions(args.target)
    reference = functions(args.reference)
    roles = {
        'DrawVertices': 0x828642E8, 'DrawIndexedVertices': 0x828646D8,
        'BeginVertices': 0x828638F0, 'BeginIndexedVertices': 0x82863DD0,
        'ClearF': 0x8238B110, 'BeginTiling': 0x8237B818,
        'EndTiling': 0x8237BB70, 'ResolveWorker': 0x82389030,
        'RegisterVertexShader': 0x82372060, 'RegisterPixelShader': 0x82371D78,
        'VertexDeclaration': 0x82372468, 'SetFVF': 0x823714E8,
        'VertexShaderBind': 0x8237B400,
    }
    tf = {addr: features(insns) for addr, insns in target.items() if len(insns) >= 8}
    out = {'warning': 'Static similarity only; verify arguments, device fields and runtime coverage before hooking.',
           'functions_scanned': len(target), 'roles': {}}
    for role, addr in roles.items():
        source = reference.get(addr)
        if not source:
            out['roles'][role] = {'reference_missing': True}
            continue
        rf = features(source)
        scores = []
        for candidate, cf in tf.items():
            size_ratio = len(target[candidate]) / len(source)
            if not 0.4 <= size_ratio <= 2.5:
                continue
            intersection = sum((rf & cf).values())
            score = 2 * intersection / (sum(rf.values()) + sum(cf.values()))
            if score > 0.1:
                scores.append({'address': f'0x{candidate:08X}', 'similarity': round(score, 4),
                               'instructions': len(target[candidate])})
        scores.sort(key=lambda item: item['similarity'], reverse=True)
        out['roles'][role] = {'reference': f'0x{addr:08X}', 'reference_instructions': len(source),
                              'candidates': scores[:3]}
    pathlib.Path(args.output).write_text(json.dumps(out, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(out, indent=2))

if __name__ == '__main__':
    main()
