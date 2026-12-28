import os
import re
import subprocess
import sys

dll, game = sys.argv[1:3]
system = os.path.join(os.environ['SystemRoot'], 'System32')


def dump(flag, path):
    out = subprocess.run(['dumpbin', flag, path], capture_output=True, check=True).stdout
    return out.decode('cp1252', 'replace')


def read_imports(path):
    imports = {}
    names = None
    for line in dump('/imports', path).splitlines():
        if m := re.match(r'^    (\S+\.(?:dll|exe))$', line, re.I):
            names = imports.setdefault(m[1], [])
        elif (m := re.match(r'^\s+[0-9A-F]+ (\S+)$', line)) and names is not None:
            names.append(m[1])
    return imports


problems = 0
for name, used in read_imports(dll).items():
    path = os.path.join(game, name)
    if os.path.exists(path):
        exports = set(dump('/exports', path).split())
        missing = [n for n in used if n not in exports]
        print(f'{name}: {len(used)} used, {len(missing)} missing', *missing[:5])
        problems += len(missing)
    elif os.path.exists(os.path.join(system, name)) or name.lower().startswith('api-ms-'):
        print(f'{name}: Windows')
    else:
        print(f'{name}: NOT FOUND')
        problems += 1

print(f'{problems} PROBLEMS' if problems else 'ALL OK')
sys.exit(problems > 0)
