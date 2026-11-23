"""Decode the version-1 RAM snapshot exported by J-Link savebin."""
import argparse
import json
from pathlib import Path
import struct

parser = argparse.ArgumentParser()
parser.add_argument('snapshot', type=Path)
args = parser.parse_args()
data = args.snapshot.read_bytes()
words = struct.unpack('<' + 'I'*(len(data)//4), data)
names = ['version','services','service_max','generation_max','commit_max',
         'anomalies','saved','edge_polls','edges','short_intervals','long_intervals',
         'poll_gap_max','interval_min','interval_max','short_saved']
result = dict(zip(names, words))
result['service_events'] = [dict(zip(
    ['cycle','event','flags','remaining_before','remaining_after','duration',
     'timer_cnt','timer_arr','level_dma_remaining'], words[15+i*9:24+i*9]))
    for i in range(min(result['saved'],32))]
offset = 15+32*9
result['short_edges'] = [dict(zip(['cycle','level','interval','max_poll_gap'],
    words[offset+i*4:offset+i*4+4])) for i in range(min(result['short_saved'],32))]
offset += 32*4
result.update(zip(['finished','started_ms','ended_ms'],words[offset:offset+3]))
diag = ['frames','queue_full','dma_blocks','dma_errors','refill_late','timer_hz','discontinuities']
result['before'] = dict(zip(diag,words[offset+3:offset+10]))
result['after'] = dict(zip(diag,words[offset+10:offset+17]))
if words[0] == 2:
    result.update(zip(['generated','period_min','period_max'],words[offset+17:offset+20]))
result['delta'] = {k:result['after'][k]-result['before'][k] for k in diag}
if not result['finished']:
    result['delta'] = None
    result['warning'] = 'Snapshot is not sealed; no complete-interval deltas are valid.'
result['microseconds_at_32MHz'] = {k:result[k]/32 for k in
    ['service_max','generation_max','commit_max','poll_gap_max','interval_min','interval_max']}
if not result['edge_polls']:
    for k in ['poll_gap_max','interval_min','interval_max']:
        result['microseconds_at_32MHz'][k] = None
args.snapshot.with_suffix('.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
print(json.dumps(result,indent=2))
