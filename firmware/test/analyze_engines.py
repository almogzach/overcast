#!/usr/bin/env python3
# Poly-4 — analyzes engine renders: pitch accuracy (cents) and loudness.
import glob
import math
import os
import sys

import numpy as np

SR = 32000.0
OUT = sys.argv[1] if len(sys.argv) > 1 else 'poly4/test/out'


def load(path):
  return np.fromfile(path, dtype='<f4')


def fundamental(x, expected):
  seg = x[int(0.5 * SR):int(7.9 * SR)]
  seg = seg - seg.mean()
  w = np.hanning(len(seg))
  n = 1 << 21
  spectrum = np.abs(np.fft.rfft(seg * w, n))
  freqs = np.fft.rfftfreq(n, 1.0 / SR)
  lo = expected * 2 ** (-1.0 / 12)
  hi = expected * 2 ** (1.0 / 12)
  # Energy-weighted centre within +-40 cents: the perceived pitch of a
  # detuned ensemble (several partials a few cents apart) is their centre.
  lo = expected * 2 ** (-40.0 / 1200)
  hi = expected * 2 ** (40.0 / 1200)
  idx = np.where((freqs > lo) & (freqs < hi))[0]
  power = spectrum[idx] ** 2
  return float(np.sum(freqs[idx] * power) / np.sum(power))


def main():
  worst = 0.0
  print('PITCH (cents error of the measured fundamental vs. equal temperament)')
  rows = {}
  for path in sorted(glob.glob(os.path.join(OUT, 'pitch_*.f32'))):
    name = os.path.basename(path)[6:-4]
    engine, midi, timbre = name.split('_')
    midi = int(midi)
    if engine == 'organ' and timbre != '0':
      continue  # 16' drawbar sits an octave below by design
    expected = 440.0 * 2 ** ((midi - 69) / 12.0)
    f = fundamental(load(path), expected)
    cents = 1200 * math.log2(f / expected)
    worst = max(worst, abs(cents))
    rows.setdefault((engine, timbre), []).append((midi, cents))
  for (engine, timbre), values in sorted(rows.items()):
    print('  %-8s timbre %-3s ' % (engine, timbre) +
          '  '.join('C%d:%+5.2f' % (m // 12 - 1, c) for m, c in values))
  print('  worst |error| = %.2f cents' % worst)

  print('\nLEVEL (RMS / peak, dBFS of the synth bus, default chord C3 maj7 open)')
  engine_rms = {}
  for engine in ['strings', 'organ', 'choir', 'fm']:
    cells = []
    for timbre in [0, 25, 50, 75, 100]:
      x = load(os.path.join(OUT, 'level_%s_%d.f32' % (engine, timbre)))
      seg = x[int(1.0 * SR):]
      rms = 20 * math.log10(np.sqrt(np.mean(seg ** 2)) + 1e-12)
      peak = 20 * math.log10(np.max(np.abs(seg)) + 1e-12)
      engine_rms.setdefault(engine, []).append(rms)
      cells.append('t%-3d %6.1f/%5.1f' % (timbre, rms, peak))
    print('  %-8s ' % engine + '  '.join(cells))
  means = {e: float(np.mean(v)) for e, v in engine_rms.items()}
  target = float(np.mean(list(means.values())))
  print('\n  mean RMS per engine: ' + ', '.join('%s %.2f dB' % (e, m) for e, m in means.items()))
  print('  trims to equalize at %.2f dB: ' % target +
        ', '.join('%s %.4f' % (e, 10 ** ((target - m) / 20)) for e, m in means.items()))
  spread = {e: max(v) - min(v) for e, v in engine_rms.items()}
  print('  RMS spread across TIMBRE: ' + ', '.join('%s %.1f dB' % (e, s) for e, s in spread.items()))


if __name__ == '__main__':
  main()
