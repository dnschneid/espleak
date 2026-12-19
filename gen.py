# Extract sensor_update's lambda from espleak.yaml, resolve ${substitutions}, emit lambda.inc
import re, sys
y = open(sys.argv[1]).read()
subs = dict(re.findall(r"^  (\w+): +'?([^'#\n]*?)'?\s*(?:#.*)?$", y.split('\nesphome:')[0], re.M))
def sub(t):
    for _ in range(5):
        t = re.sub(r'\$\{(\w+)\}', lambda m: subs[m.group(1)], t)
    return t
i = y.index('- id: sensor_update')
j = y.index('- lambda: |-', i)
lines = y[j:].split('\n')[1:]
ind = len(lines[0]) - len(lines[0].lstrip())
body = []
for l in lines:
    if l.strip() and len(l) - len(l.lstrip()) < ind:
        break
    body.append(l[ind:])
open(sys.argv[2], 'w').write(sub('\n'.join(body)))
print(len(body), 'lines extracted')
