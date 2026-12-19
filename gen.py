# Extract a lambda (by its script or component id, default sensor_update) from espleak.yaml, resolve ${substitutions}
# usage: gen.py espleak.yaml out.inc [id]
import re, sys
y = open(sys.argv[1]).read()
subs = dict(re.findall(r"^  (\w+): +'?([^'#\n]*?)'?\s*(?:#.*)?$", y.split('\nesphome:')[0], re.M))
# multi-line quoted values (e.g. flowmon_config); YAML folds their line breaks into spaces
subs.update((k, ' '.join(v.split())) for k, v in re.findall(r"^  (\w+): +'([^']*\n[^']*)'", y.split('\nesphome:')[0], re.M))
def sub(t):
    for _ in range(5):
        t = re.sub(r'\$\{(\w+)\}', lambda m: subs[m.group(1)], t)
    return t
name = sys.argv[3] if len(sys.argv) > 3 else 'sensor_update'
i = re.search(r'\bid: ' + name + r'\n', y).start()
j = y.index('lambda: |-', i)
lines = y[j:].split('\n')[1:]
ind = len(lines[0]) - len(lines[0].lstrip())
body = []
for l in lines:
    if l.strip() and len(l) - len(l.lstrip()) < ind:
        break
    body.append(l[ind:])
open(sys.argv[2], 'w').write(sub('\n'.join(body)))
print(len(body), 'lines extracted')
