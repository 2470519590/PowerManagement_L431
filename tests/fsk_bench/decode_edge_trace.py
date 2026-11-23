"""Decode J-Link EXTI observer RAM (timestamps are ISR times, not captures)."""
import argparse
import json
from pathlib import Path
import struct

parser = argparse.ArgumentParser()
parser.add_argument('snapshot', type=Path)
args = parser.parse_args()
raw = args.snapshot.read_bytes()
words = struct.unpack('<'+'I'*(len(raw)//4),raw)
names = ['version','finished','started_ms','ended_ms','irqs','blackout_epoch',
         'adjacent_visible','crossed_blackout','short_visible','long_visible',
         'interval_min','interval_max','latency_cnt_max','saved']
result = dict(zip(names,words))
record_names = ['cycle','interval','cnt','arr','gpio','blackout_epoch','dma_isr','remaining']
result['events'] = [dict(zip(record_names,words[14+8*i:22+8*i]))
                    for i in range(min(32,result['saved']))]
if len(words)>270:
    result['contexts'] = [[dict(zip(['cycle','interval','cnt','epoch'],
        words[270+i*16+j*4:274+i*16+j*4])) for j in range(4)]
        for i in range(min(32,result['saved']))]
result['visible_interval_us'] = [result['interval_min']/32,result['interval_max']/32]
result['interval_accounting_ok'] = (result['adjacent_visible'] + result['crossed_blackout']
                                    == max(0, result['irqs']-1))
result['visible_fraction'] = result['adjacent_visible']/max(1,result['irqs']-1)
result['duration_ms'] = result['ended_ms']-result['started_ms'] if result['finished'] else None
if not result['finished']:
    result['warning'] = 'Unsealed snapshot: readout may perturb the active measurement.'
result['note'] = ('All IRQs counted. Adjacent-visible samples exclude crossings of the driver IRQ-masked '
                  'section or CNT>100 ISR latency indications on either endpoint. These are diagnostic '
                  'classifications only; not every physical edge is observed, and no receiver/output filtering is applied.')
args.snapshot.with_suffix('.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
print(json.dumps(result,indent=2))
