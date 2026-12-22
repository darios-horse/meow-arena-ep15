"""Verify all 30 entries and recompute the leaderboard from match outcomes."""
import csv
import gzip
import hashlib
import json
import random
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here / 'upstream'))
import rating
import score

def load(name):
    return json.loads((here / name).read_text(encoding='utf8'))

def check(ok, what):
    if not ok:
        raise ValueError(what)

roster = load('roster.json')
names = list(roster['players'])
check(len(names) == 30, 'roster')
for name, info in roster['players'].items():
    data = (here.parent / info['file']).read_bytes().replace(b'\r\n', b'\n')
    check(hashlib.sha256(data).hexdigest() == info['sha256'], name)
obs = []
with gzip.open(here / 'matches.jsonl.gz', 'rt', encoding='utf8') as f:
    for i, line in enumerate(f, 1):
        r = json.loads(line)
        check(r['id'] == i and set(r['names']) <= roster['players'].keys(), i)
        check(r['names'] == [p['name'] for p in r['players']], i)
        obs.extend(score.observations([r]))
check(len(obs) == 174192, 'match count')
seed = roster['seed']
lot = names.copy()
random.Random(seed + ':ranking').shuffle(lot)
boot = 0 if '--quick' in sys.argv else 1000
result = rating.individual(obs, names, lot, seed, boot=boot)
ref = load('ranking.json')
check(result['ranking'] == ref['ranking'], 'ranking')
with (here / 'standings.csv').open(encoding='utf-8-sig') as f:
    rows = list(csv.reader(f))[1:]
check([r[0] for r in rows] == result['ranking'], 'CSV order')
for row in rows:
    name = row[0]
    p = result['players'][name]
    for j, key in enumerate(('duel_rating', 'ffa_rating', 'rating')):
        check(score.close(p[key], ref['players'][name][key]), (name, key))
        check(row[6+j] == format(p[key], '+.1f'), (name, 'CSV', key))
        if boot:
            ci = key + '_ci95'
            check(score.close(p[ci], ref['players'][name][ci]), (name, ci))
    print('%2d  %+8.1f  %s' % (p['rank'], p['rating'], name))
print('OK: 30 sources, 174192 matches, %d bootstrap samples' % boot)
