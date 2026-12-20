# Summarise run2.sh output: python3 summ2.py <outdir>
import re, sys, collections, statistics as st
d = sys.argv[1]
def maxexact(l):
    best = 0
    for r, e in re.findall(r' (\d+):(-?\d+)B?', l):
        if abs(int(e)) > 4: break
        best = int(r)
    return best
rate = list(open(f'{d}/rate.txt'))
rates = [maxexact(l) for l in rate]
healthy = list(open(f'{d}/healthy.txt')) + rate
print(f'healthy runs: {len(healthy)}, false flags: {sum("FALSEFLAG" in l for l in healthy)}, '
      f'calibration failures: {sum(" cal=11" not in l for l in healthy)}, reboots: {sum("reboots=0" not in l for l in healthy)}')
print(f'max exact rate: median {st.median(rates)}, range {min(rates)}-{max(rates)} cycles/s')
by = collections.defaultdict(list)
for l in healthy: by[l.split()[0]].append(l)
for t, ls in sorted(by.items()):
    if t == 'backfwd': print(t, dict(collections.Counter(re.search(r'net_err=(-?\d+)', l).group(1) for l in ls)))
    if t == 'osc': print(t, 'max |net|', max(abs(int(x)) for l in ls for x in re.findall(r'net=(-?\d+)', l)))
    if t == 'still': print(t, 'worst net', max(int(re.search(r'worst_net=(\d+)', l).group(1)) for l in ls))
    if t == 'leak': print(t, 'first step median', st.median(int(re.search(r'first_step=(\d+)', l).group(1)) for l in ls),
                          's; 1h error', dict(collections.Counter(re.search(r'leak1h_err=(-?\d+)', l).group(1) for l in ls)))
    if t == 'drift': print(t, dict(collections.Counter(x for l in ls for x in re.findall(r'(k[\d.]+:err=-?\d+)', l))))
    if t == 'recal': print(t, 'sign mismatches', sum(('sign=+1' in l) != ('sign2=+1' in l) for l in ls))
    if t == 'burst': print(t, dict(sorted(collections.Counter(x for l in ls for x in re.findall(r'(\d+):ALARM', l)).items(), key=lambda kv: int(kv[0]))), 'alarms of', len(ls))
print()
rows = collections.defaultdict(list)
for l in open(f'{d}/faults.txt'):
    kind, on = re.search(r'fault=(\w+) on=(\w)', l).groups()
    flags = {a: (w, float(t)) for a, w, t in re.findall(r'flag(\w)=([\w ]+?)@(-?[\d.]+)s', l)}
    rows[(kind, on)].append((flags, int(re.search(r' err=(-?\d+)', l).group(1)), int(re.search(r'active=(-?\d+)', l).group(1))))
print(f'{"fault":9} on  n  right wrong none  {"reasons":32} flag time s (med/max)  count error (med/worst)  active at end')
for (kind, on), rs in sorted(rows.items()):
    other = 'B' if on == 'A' else 'A'
    right = sum(on in f and other not in f for f, _, _ in rs)
    wrong = sum(other in f for f, _, _ in rs)
    none = sum(not f for f, _, _ in rs)
    reasons = dict(collections.Counter(f[on][0] for f, _, _ in rs if on in f))
    ts = [f[on][1] for f, _, _ in rs if on in f]
    errs = [e for _, e, _ in rs]
    print(f'{kind:9} {on} {len(rs):3} {right:5} {wrong:5} {none:4}  {str(reasons):32} '
          f'{(f"{st.median(ts):.1f}/{max(ts):.1f}" if ts else "-"):22} {f"{st.median(errs)}/{max(errs, key=abs)}":24} '
          f'{dict(collections.Counter(a for _, _, a in rs))}')
print()
dr = collections.defaultdict(list)
for l in open(f'{d}/deadrec.txt'):
    dr[int(re.search(r'deadrec=(\d)', l).group(1))].append(l)
for which, ls in sorted(dr.items()):
    print(f'deadrec {"AB"[which] if which < 2 else "both"}: count error',
          dict(collections.Counter(re.search(r' err=(-?\d+)', l).group(1) for l in ls)),
          'active', dict(collections.Counter(re.search(r'active=(-?\d+)', l).group(1) for l in ls)),
          'status', dict(collections.Counter(re.search(r'status="([^"]*)"', l).group(1) for l in ls)),
          'reboots', sum('reboots=0' not in l for l in ls))

dis = collections.defaultdict(list)
for l in open(f'{d}/disabled.txt'):
    dis[int(re.search(r'disabled=(\d)', l).group(1))].append(l)
for which in sorted(dis):
    ls = dis[which]
    field = lambda k: dict(collections.Counter(re.search(k + r'=(-?\d+)', l).group(1) for l in ls))
    print(f'disabled {"AB"[which]}: count error', field('err'), 'active', field('active'), 'failure', field('failure'),
          'power cycles', field('cycles'), 'status', dict(collections.Counter(re.search(r'status="([^"]*)"', l).group(1) for l in ls)))
