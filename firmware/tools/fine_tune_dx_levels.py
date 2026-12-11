#!/usr/bin/env python3
"""Fine-tunes the levels of the DX7 banks that factory slots use, on the
real module path (controls, synth, effects, master), after
headroom_test --calibrate-dx has set every built-in voice.

For each bank:slot pair, every voice plays the slot's chord with TRIG held,
around C2, C3 and C4 (preview --bank). Loudness = the loudest 400 ms; every
voice is moved to the bank's median loudness, but its peaks stay 2 dB under
the master limiter and its chords under the clipper cap measured by
headroom_test (0.7). Three passes. Run from the eurorack root:

  build/poly4_test/headroom_test --calibrate-dx poly4/dsp/dx/dx_voice_trim.inc 2> /tmp/cal.log
  bash poly4/test/build_host.sh preview
  python3 poly4/tools/fine_tune_dx_levels.py /tmp/cal.log 3:3 4:4
"""
import subprocess, wave, numpy as np, re, sys
INC = 'poly4/dsp/dx/dx_voice_trim.inc'
PV = 'build/poly4_test/preview'
CAL = sys.argv[1]   # headroom_test --calibrate-dx stderr (clip-in per voice)
PAIRS = [tuple(int(v) for v in a.split(':')) for a in sys.argv[2:]] or [(3, 3), (4, 4)]
clip = {}
for line in open(CAL):
    m = re.match(r'bank (\d) voice +(\d+) .* clip-in ([\d.]+)', line)
    if m: clip[(int(m.group(1)), int(m.group(2)))] = float(m.group(3))
def load():
    t = open(INC).read()
    body = t[t.index('= {') + 3:]
    rows = re.findall(r'\{([^}]*)\}', body)
    return t, [[int(v) for v in r.split(',')] for r in rows]
def save(t, rows):
    head = t[:t.index('= {') + 3]
    out = head + '\n' + ''.join('  {' + ', '.join(str(v) for v in r) + '},\n' for r in rows) + '};\n'
    open(INC, 'w').write(out)
def measure(bank, slot):
    loud = np.zeros(32); peak = np.full(32, -99.0)
    for volts in (1.0, 2.0, 3.0):
        subprocess.run([PV, '/tmp/fine_tune_dx.wav', '--bank', str(bank), str(slot), str(volts)], check=True, capture_output=True)
        w = wave.open('/tmp/fine_tune_dx.wav')
        x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).reshape(-1, 2).astype(float) / 32768
        sr = 32000
        for v in range(32):
            s = x[int((0.4 + v * 2.4) * sr):int((2.0 + v * 2.4) * sr)]
            win = [np.mean(s[i:i + 12800] ** 2) for i in range(0, len(s) - 12800, 1600)]
            loud[v] += 10 * np.log10(max(win)) / 3
            peak[v] = max(peak[v], 20 * np.log10(np.abs(s).max()))
    return loud, peak
LIMIT = 20 * np.log10(0.891 * 114 / 255)   # limiter ceiling at the DAC
for it in range(3):
    t, rows = load()
    report = []
    for bank, slot in PAIRS:
        loud, peak = measure(bank, slot)
        target = np.median(loud)
        for v in range(32):
            q = rows[bank][v]
            corr = target - loud[v]
            corr = min(corr, (LIMIT - 2.0) - peak[v])           # limiter idle
            new = q / 4.0 + corr
            cap = 20 * np.log10(0.7 / clip[(bank, v)])          # clipper headroom
            new = min(new, cap, 9.0)
            rows[bank][v] = int(round(new * 4))
        report.append('bank %d: spread %.1f dB, peak max %.1f dBFS' % (bank, loud.max() - loud.min(), peak.max()))
    save(t, rows)
    print('pass', it, '; '.join(report))
    subprocess.run(['bash', '-c', 'bash poly4/test/build_host.sh preview >/dev/null'], check=True)
for bank, slot in PAIRS:
    loud, peak = measure(bank, slot)
    print('final bank %d: loudness %.1f..%.1f (spread %.1f), peak max %.1f dBFS (limiter %.1f)' % (bank, loud.min(), loud.max(), loud.max() - loud.min(), peak.max(), LIMIT))
