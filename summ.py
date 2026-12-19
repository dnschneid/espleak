import sys, re, statistics
best = []; fails = 0; bursts_low = 0
for l in open(sys.argv[1]):
    if 'CAL_FAIL' in l: fails += 1; continue
    m = 0
    for r, e in re.findall(r' (\d+):(-?\d+)B?', l):
        if abs(int(e)) <= 4: m = int(r)
        else: break
    best.append(m)
    bursts_low += len(re.findall(r' (?:5|10|15|20|25|30):-?\d+B', l))
print(f"max exact rate median {statistics.median(best) if best else '-'} range {min(best) if best else '-'}-{max(best) if best else '-'} cyc/s; cal fails {fails}/30; burst alarms <=30 cyc/s: {bursts_low}")
