import os
import re
import subprocess
import sys

dll, out = sys.argv[1:3]
os.makedirs(out, exist_ok=True)
exports = subprocess.run(['dumpbin', '/exports', dll], capture_output=True, check=True).stdout.decode('cp1252', 'replace')

names = []
for line in exports.splitlines():
    m = re.match(r'\s+\d+\s+[0-9A-F]+\s+[0-9A-F]{8}\s+(\S+)', line)
    m = m or re.match(r'\s+\d+\s+[0-9A-F]+\s+(\S+) \(forwarded', line)
    if m:
        names.append(m[1])

def_file = os.path.join(out, 'Geode.def')
with open(def_file, 'w') as f:
    f.write('LIBRARY Geode.dll\nEXPORTS\n')
    f.writelines(f'  {n}\n' for n in names)

lib = os.path.join(out, 'Geode.lib')
subprocess.run(['lib', '/nologo', '/machine:x64', f'/def:{def_file}', f'/out:{lib}'], check=True, stdout=subprocess.DEVNULL)
print(len(names), 'exports')
