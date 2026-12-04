# Usage: python tests/arduino_prototype_check.py <sketch.ino> <out.ino>  (then compile out.ino with the host_sim stubs)
# Emulates Arduino IDE's automatic prototype insertion (before the first function definition).
import re, sys, pathlib
src, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
lines = src.read_text(encoding='utf-8').splitlines()
pat = re.compile(r'^(static\s+)?[A-Za-z_][\w:<>\s\*&]*?\s+\**(\w+)\s*\(([^;{}]*)\)\s*\{')
protos, first = [], None
for i, l in enumerate(lines):
    m = pat.match(l)
    if m and m.group(2) not in ('if', 'for', 'while', 'switch'):
        sig = l[:m.end()].rstrip().rstrip('{').rstrip()
        protos.append(sig + ';')
        if first is None: first = i
out.parent.mkdir(parents=True, exist_ok=True)
lines[first:first] = ['#line 1 "auto-prototypes"'] + protos
out.write_text('\n'.join(lines), encoding='utf-8')
print(f'{len(protos)} prototypes inserted before line {first + 1}')
