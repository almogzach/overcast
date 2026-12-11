#!/usr/bin/env python3
# Poly-4 — generates the default configuration block.
#
# Outputs:
#   poly4/config_default.inc   C++ aggregate initializer for poly4::Config
#   poly4/tools/config_default.json   the same data model (for the configurator)
#
# The field order below MUST match struct Config in poly4/config.h.
import itertools
import math
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..')

PARAMS = [
  'TIMBRE', 'CHARACTER', 'CUTOFF', 'CHORD', 'VOICING', 'TABLE',
  'ATTACK', 'RELEASE', 'ENV_FILTER', 'DRIFT',
  'SPREAD',
  'DELAY_TIME', 'DELAY_FEEDBACK', 'DELAY_TONE', 'DELAY_WOW', 'DELAY_MIX',
  'CHORUS_RATE', 'CHORUS_DEPTH', 'CHORUS_TONE', 'CHORUS_MODE', 'CHORUS_MIX',
  'REVERB_PREDELAY', 'REVERB_DECAY', 'REVERB_TONE', 'REVERB_MOD', 'REVERB_MIX',
  'VOLUME', 'WIDTH', 'MASTER_FILTER', 'TAPE', 'GLOBAL_MIX', 'GLIDE']
P = {name: i for i, name in enumerate(PARAMS)}
P[None] = 0xff
MAX_PARAMS = 32
NUM_SLOT_PARAMS = 10
LAYERS = ['SYNTH', 'SYNTH_SHIFT', 'FX_1', 'FX_2', 'FX_3', 'FX_4']
KNOBS = ['POSITION', 'SIZE', 'DENSITY', 'TEXTURE', 'BLEND']


def u8(x):
  return max(0, min(255, int(round(x * 255.0))))


# --- Chord tables (cents above the root, 4 voices, ascending) ---------------

LUSH = [  # name, cents
  ('maj7',   [0, 400, 700, 1100]),
  ('maj9',   [0, 400, 1100, 1400]),
  ('add9',   [0, 400, 700, 1400]),
  ('6/9',    [0, 400, 900, 1400]),
  ('maj7#11', [0, 400, 1100, 1800]),
  ('m7',     [0, 300, 700, 1000]),
  ('m9',     [0, 300, 1000, 1400]),
  ('m(add9)', [0, 300, 700, 1400]),
  ('m11',    [0, 300, 1000, 1700]),
  ('9sus4',  [0, 500, 1000, 1400]),
  ('sus2',   [0, 200, 700, 1200]),
  ('quartal', [0, 500, 1000, 1500]),
]

JUST = [
  ('fifth drone',   [0, 702, 1200, 1902]),
  ('just major',    [0, 386, 702, 1200]),
  ('just minor',    [0, 316, 702, 1200]),
  ('just maj7',     [0, 386, 702, 1088]),
  ('harmonic 7th',  [0, 386, 702, 969]),
  ('just add9',     [0, 386, 702, 1404]),
  ('just minor 9',  [0, 316, 702, 1404]),
  ('8:9:10:12',     [0, 204, 386, 702]),
  ('just sus4',     [0, 498, 702, 1200]),
  ('stacked fifths', [0, 702, 1404, 1902]),
  ('4:6:7:9',       [0, 702, 969, 1404]),
  ('6:7:9:11',      [0, 267, 702, 1049]),
]

MAQAM = [
  ('neutral triad',   [0, 350, 700, 1200]),
  ('rast 7',          [0, 350, 700, 1050]),
  ('bayati cluster',  [0, 150, 500, 700]),
  ('bayati open',     [0, 500, 700, 1350]),
  ('saba',            [0, 150, 300, 1000]),
  ('hijaz',           [0, 400, 700, 1300]),
  ('sikah',           [0, 350, 550, 1050]),
  ('neutral seconds', [0, 150, 350, 550]),
  ('neutral 6/9',     [0, 350, 850, 1550]),
  ('wide neutral',    [0, 700, 1050, 1550]),
  ('neutral fourths', [0, 550, 1050, 1550]),
  ('bright neutral',  [0, 350, 1050, 1550]),
]


def tonnetz():
  """12 triads linked by neo-Riemannian P/L/R moves starting on the root's
  major triad, each voiced with minimal motion from the previous one, plus
  the lowest note doubled an octave up as the 4th voice."""
  def triad(root, minor):
    return [root % 12, (root + (3 if minor else 4)) % 12, (root + 7) % 12]

  def op(root, minor, name):
    if name == 'P':
      return root, not minor
    if name == 'L':
      return ((root + 4) % 12, True) if not minor else ((root + 8) % 12, False)
    if name == 'R':
      return ((root + 9) % 12, True) if not minor else ((root + 3) % 12, False)

  ops = ['P', 'L', 'P', 'L', 'P', 'R', 'P', 'L', 'P', 'L', 'P']
  root, minor = 0, False
  chords = [(root, minor)]
  for o in ops:
    root, minor = op(root, minor, o)
    chords.append((root, minor))

  names = ['C', 'Db', 'D', 'Eb', 'E', 'F', 'Gb', 'G', 'Ab', 'A', 'Bb', 'B']
  out = []
  previous = [0, 4, 7]  # C major, close position
  for r, m in chords:
    pcs = triad(r, m)
    best = None
    for perm in itertools.permutations(pcs):
      for octs in itertools.product([0, 12], repeat=3):
        notes = sorted(p + o for p, o in zip(perm, octs))
        if notes[0] < 0 or notes[-1] > 19:
          continue
        cost = sum(abs(a - b) for a, b in zip(notes, previous))
        if best is None or cost < best[0]:
          best = (cost, notes)
    notes = best[1]
    previous = notes
    voices = notes + [notes[0] + 12]
    out.append(('%s%s' % (names[r], 'm' if m else ''), [v * 100 for v in sorted(voices)]))
  return out


TABLES = [('Lush', LUSH), ('Just / Drone', JUST),
          ('Neo-Riemannian', tonnetz()), ('Quarter-tone / Maqam', MAQAM)]

NOTE_VALUES = [  # name, beats (quarter = 1)
  ('1/32', 0.125), ('1/16T', 1 / 6.0), ('1/16', 0.25), ('1/8T', 1 / 3.0),
  ('1/16.', 0.375), ('1/8', 0.5), ('1/4T', 2 / 3.0), ('1/8.', 0.75),
  ('1/4', 1.0), ('1/4.', 1.5), ('1/2', 2.0), ('1/1', 4.0)]

PARAM_DEFAULT = {
  # Per-slot entries are not used by setup format 4 (see SLOTS); kept so the
  # block layout stays one byte per parameter.
  'TIMBRE': 0.5,
  'CHARACTER': 0.5,
  'CUTOFF': 0.8,              # ~6.5 kHz (250 Hz .. 14.4 kHz)
  'CHORD': 0.5 / 12,          # chord 1
  'VOICING': 5.5 / 8,         # "open" voicing
  'TABLE': 0.5 / 4,           # table 1 (Lush)
  'ATTACK': 0.63,             # ~600 ms (5 ms .. 10 s); also the chord-change swell
  'RELEASE': 0.738,           # ~2.5 s
  'ENV_FILTER': 0.0,          # no envelope filter sweep (no 'quack')
  'DRIFT': 0.4,
  # Global.
  'SPREAD': 0.7,
  'DELAY_TIME': 0.62,         # ~365 ms free (1/8. when clocked)
  'DELAY_FEEDBACK': 0.4,      # 4 repeats (endless at 0.7)
  'DELAY_TONE': 0.5,          # flat
  'DELAY_WOW': 0.0,           # clean
  'DELAY_MIX': 0.3,
  'CHORUS_RATE': 0.35,
  'CHORUS_DEPTH': 0.5,
  'CHORUS_TONE': 0.5,         # flat
  'CHORUS_MODE': 0.5 / 4,     # I
  'CHORUS_MIX': 0.0,          # off until turned up
  'REVERB_PREDELAY': 0.35,    # ~25 ms (0..120 ms, x^1.5 curve)
  'REVERB_DECAY': 0.55,       # ~4.7 s
  'REVERB_TONE': 0.5,         # high cut 8 kHz, low cut 20 Hz
  'REVERB_MOD': 0.4,
  'REVERB_MIX': 0.35,
  'VOLUME': 0.5,              # unity
  'WIDTH': 0.5,               # 1.0x
  'MASTER_FILTER': 0.5,       # off
  'TAPE': 0.0,                # clean (bypassed)
  'GLOBAL_MIX': 1.0,          # effects as set on their pages
  'GLIDE': 0.0,               # off (5 ms .. 2 s when turned up)
}

ENGINE_NAMES = ['Ensemble Strings', 'Tonewheel Organ', 'Vox Choir', 'FM Glass Pad', 'DX7']
DX_BANK_NAMES = ['Bass and synth', 'Keys and percussion', 'Organ, pads and strings',
                 'Orchestra: cellos, strings, horns, brass', 'Keys and electric pianos',
                 'User bank 1', 'User bank 2', 'User bank 3']
STRINGS_WAVES = ['Saw ensemble', 'Pulse (PWM)', 'Saw + pulse']
STRUM_MAX_MS = 80.0   # slot_strum 255

SLOT_PARAMS = PARAMS[:NUM_SLOT_PARAMS]


def attack(seconds):   # ExpMap(x, 0.005, 10)
  return math.log(seconds / 0.005) / math.log(2000.0)


def release(seconds):  # ExpMap(x, 0.05, 10)
  return math.log(seconds / 0.05) / math.log(200.0)


def cutoff(hz):        # ExpMap(x, 250, 14400)
  return math.log(hz / 250.0) / math.log(14400.0 / 250.0)


def step(i, n):
  return (i + 0.5) / n


VOICING = {'close': 0, 'inv1': 1, 'inv2': 2, 'inv3': 3, 'drop2': 4, 'open': 5, 'wide': 6, 'bass': 7}

# Factory power-up lineup: each slot shows a different side of the module.
SLOTS = [
  # 1 Strings: deep-house chord stab (triggered; a chord change fires it too).
  dict(engine=0, drone=0, values=dict(
    TIMBRE=0.35, CHARACTER=0.2, CUTOFF=cutoff(1200), CHORD=step(6, 12),      # m9
    VOICING=step(VOICING['inv2'], 8), TABLE=step(0, 4), ATTACK=0.0,
    RELEASE=release(0.25), ENV_FILTER=0.6, DRIFT=0.15)),
  # 2 Choir: the v0.9 just-intonation choir, as a playable pad: triggered,
  # 0.3 s attack, 1.5 s release (no drone).
  dict(engine=2, drone=0, values=dict(
    TIMBRE=0.5, CHARACTER=0.4, CUTOFF=0.85, CHORD=step(5, 12),               # just add9
    VOICING=step(VOICING['open'], 8), TABLE=step(1, 4), ATTACK=attack(0.3),
    RELEASE=release(1.5), ENV_FILTER=0.0, DRIFT=0.55)),
  # 3 DX7 orchestra (bank 4: cellos, strings, horns, brass), STRINGS 2, 6/9
  # open (triggered). TIMBRE sweeps cellos and basses, strings, horns, brass.
  dict(engine=4, drone=0, bank=3, values=dict(
    TIMBRE=step(11, 32), CHARACTER=0.5, CUTOFF=0.9, CHORD=step(3, 12),       # 6/9
    VOICING=step(VOICING['open'], 8), TABLE=step(0, 4), ATTACK=attack(0.1),
    RELEASE=release(1.5), ENV_FILTER=0.0, DRIFT=0.1)),
  # 4 DX7 keys (bank 5: Plaits' keys, then electric pianos), E.PIANO 1, maj9
  # (triggered), as in betas 1 to 5.
  dict(engine=4, drone=0, bank=4, values=dict(
    TIMBRE=step(0, 32), CHARACTER=0.5, CUTOFF=0.95, CHORD=step(1, 12),       # maj9
    VOICING=step(VOICING['close'], 8), TABLE=step(0, 4), ATTACK=0.0,
    RELEASE=release(2.5), ENV_FILTER=0.0, DRIFT=0.1)),
]

CONFIG = {
  'version': 5,
  'tables': [{'name': n, 'chords': [{'name': cn, 'cents': c} for cn, c in t]}
             for n, t in TABLES],
  'note_values': [{'name': n, 'beats': b} for n, b in NOTE_VALUES],
  'engine_names': ENGINE_NAMES,
  'dx_bank_names': DX_BANK_NAMES,
  'strings_waves': STRINGS_WAVES,
  'slot_engine': [s['engine'] for s in SLOTS],
  'slot_values': [{p: s['values'][p] for p in SLOT_PARAMS} for s in SLOTS],
  'slot_drone': [s['drone'] for s in SLOTS],
  # v1.0 per-slot engine options: DX7 bank, Strings waveform, strum (0..1).
  'slot_bank': [s.get('bank', 0) for s in SLOTS],
  'slot_wave': [s.get('wave', 0) for s in SLOTS],
  'slot_strum': [s.get('strum', 0.0) for s in SLOTS],
  # POSITION, SIZE, DENSITY, TEXTURE, BLEND for each knob layer.
  'layer_map': {
    'SYNTH':       ['CHORD', 'VOICING', 'CUTOFF', 'TIMBRE', 'CHARACTER'],
    'SYNTH_SHIFT': ['TABLE', 'DRIFT', 'ATTACK', 'RELEASE', 'ENV_FILTER'],
    'FX_1':        ['DELAY_TIME', 'DELAY_FEEDBACK', 'DELAY_TONE', 'DELAY_WOW', 'DELAY_MIX'],
    'FX_2':        ['CHORUS_RATE', 'CHORUS_DEPTH', 'CHORUS_TONE', 'CHORUS_MODE', 'CHORUS_MIX'],
    'FX_3':        ['REVERB_PREDELAY', 'REVERB_DECAY', 'REVERB_TONE', 'REVERB_MOD', 'REVERB_MIX'],
    'FX_4':        ['VOLUME', 'GLIDE', 'MASTER_FILTER', 'TAPE', 'GLOBAL_MIX'],
  },
  'cv_map': ['CHORD', 'TIMBRE', 'REVERB_MIX'],  # SIZE CV, TEXTURE CV, BLEND CV
  'chord_cv_mode': 0,
  'clock_ppqn': 1,
  'octave_lock_default': 0,
  'root_at_noon': 24,  # C1 (MIDI note) with 0 V on V/OCT
  'led_brightness': 160 / 255.0,
  # v1.0: 6 dB under v0.9 (-1 dB): the limiter ceiling lands at -8 dBFS on
  # the codec, about 5 V peak-to-peak. The setup page sets it per module.
  'output_level': 114 / 255.0,
  'voct_quantize': 1,
  'param_default': PARAM_DEFAULT,
  # v1.0 boots once into the factory lineup, even over an older save; the
  # first save on the module records this id (0 = keep the saved state).
  'defaults_id': 0x0A04,
}


def initializer(cfg):
  t = []
  for table in cfg['tables']:
    assert len(table['chords']) == 12
    rows = []
    for chord in table['chords']:
      cents = chord['cents']
      assert len(cents) == 4 and all(-2400 <= c <= 4800 for c in cents)
      rows.append('{%s}' % ', '.join('%d' % c for c in cents))
    t.append('{' + ', '.join(rows) + '}')
  notes = [max(1, min(65535, int(round(nv['beats'] * 1000)))) for nv in cfg['note_values']]
  params = [u8(cfg['param_default'][name]) for name in PARAMS] + [0] * (MAX_PARAMS - len(PARAMS))
  fields = [
    '0x46433450u',
    '%d' % cfg['version'],
    '640',
    '{' + ',\n   '.join(t) + '}',
    '{%s}' % ', '.join(str(n) for n in notes),
    '{%s}' % ', '.join(str(e) for e in cfg['slot_engine']),
    '{%s}' % ', '.join('{%s}' % ', '.join(str(u8(sv[p])) for p in SLOT_PARAMS)
                       for sv in cfg['slot_values']),
    '{%s}' % ', '.join(str(1 if d else 0) for d in cfg['slot_drone']),
    '{%s}' % ', '.join('{%s}' % ', '.join(str(P[p]) for p in cfg['layer_map'][layer])
                       for layer in LAYERS),
    '{%s}' % ', '.join(str(P[p]) for p in cfg['cv_map']),
    str(cfg['chord_cv_mode']),
    str(cfg['clock_ppqn']),
    str(cfg['octave_lock_default']),
    str(cfg['root_at_noon']),
    str(u8(cfg['led_brightness'])),
    str(u8(cfg['output_level'])),
    str(cfg['voct_quantize']),
    '{%s}' % ', '.join(str(p) for p in params),
    str(cfg['defaults_id']),
    '{%s}' % ', '.join(str(b) for b in cfg['slot_bank']),
    '{%s}' % ', '.join(str(w) for w in cfg['slot_wave']),
    '{%s}' % ', '.join(str(u8(s)) for s in cfg['slot_strum']),
    '{0}',
    '0xffffffffu',  # crc, written by finalize_bin.py
  ]
  return '// Generated by poly4/tools/gen_config.py — do not edit.\n{\n  ' + ',\n  '.join(fields) + '\n}\n'


def pack_config(cfg):
  """The 640-byte flash block (with CRC), exactly as the firmware sees it.
  Reference for the browser configurator's packer."""
  import struct
  import zlib
  out = bytearray(struct.pack('<IHH', 0x46433450, cfg['version'], 640))
  for table in cfg['tables']:
    assert len(table['chords']) == 12
    for chord in table['chords']:
      assert len(chord['cents']) == 4
      out += struct.pack('<4h', *[int(c) for c in chord['cents']])
  notes = [max(1, min(65535, int(round(nv['beats'] * 1000)))) for nv in cfg['note_values']]
  out += struct.pack('<12H', *notes)
  out += bytes(cfg['slot_engine'])
  for sv in cfg['slot_values']:
    out += bytes(u8(sv[p]) for p in SLOT_PARAMS)
  out += bytes(1 if d else 0 for d in cfg['slot_drone'])
  for layer in LAYERS:
    out += bytes(P[p] for p in cfg['layer_map'][layer])
  out += bytes(P[p] for p in cfg['cv_map'])
  out += bytes([cfg['chord_cv_mode'], cfg['clock_ppqn'], cfg['octave_lock_default'],
                cfg['root_at_noon'], u8(cfg['led_brightness']), u8(cfg['output_level']),
                cfg['voct_quantize']])
  params = [u8(cfg['param_default'][name]) for name in PARAMS] + [0] * (MAX_PARAMS - len(PARAMS))
  out += bytes(params)
  out += struct.pack('<H', cfg.get('defaults_id', 0))
  out += bytes(cfg['slot_bank'])
  out += bytes(cfg['slot_wave'])
  out += bytes(u8(s) for s in cfg['slot_strum'])
  out += bytes(86)
  assert len(out) == 636, len(out)
  out += struct.pack('<I', zlib.crc32(bytes(out)) & 0xffffffff)
  return bytes(out)


def main():
  open(os.path.join(OUT, 'config_default.inc'), 'w').write(initializer(CONFIG))
  with open(os.path.join(HERE, 'config_default.json'), 'w') as f:
    json.dump(CONFIG, f, indent=1)
  for table in CONFIG['tables']:
    print(table['name'] + ': ' + ', '.join(c['name'] for c in table['chords']))


if __name__ == '__main__':
  main()
