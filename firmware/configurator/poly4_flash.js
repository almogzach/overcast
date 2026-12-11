// Poly-4 — browser/Node flash-file builder (MIT License).
//
// Mirrors, byte for byte:
//   poly4/tools/gen_config.py  pack_config()   -> packConfig()   (setup format 5)
//   poly4/tools/qpsk_wav_encoder.py (-t stm32f4 -s 48000 -b 12000 -c 6000
//                                    -p 256)    -> encodeWav()
// and patches the config block (offset 0x200, 640 bytes) into a finalized
// firmware image. The image footer CRC skips the setup area (config block and
// user DX7 banks, 0x200 to the end of sector 2), so the patched image still
// passes the firmware's boot check.
(function (root) {
  'use strict';

  var PARAMS = [
    'TIMBRE', 'CHARACTER', 'CUTOFF', 'CHORD', 'VOICING', 'TABLE',
    'ATTACK', 'RELEASE', 'ENV_FILTER', 'DRIFT',
    'SPREAD',
    'DELAY_TIME', 'DELAY_FEEDBACK', 'DELAY_TONE', 'DELAY_WOW', 'DELAY_MIX',
    'CHORUS_RATE', 'CHORUS_DEPTH', 'CHORUS_TONE', 'CHORUS_MODE', 'CHORUS_MIX',
    'REVERB_PREDELAY', 'REVERB_DECAY', 'REVERB_TONE', 'REVERB_MOD', 'REVERB_MIX',
    'VOLUME', 'WIDTH', 'MASTER_FILTER', 'TAPE', 'GLOBAL_MIX', 'GLIDE'];
  var MAX_PARAMS = 32;
  var NUM_SLOT_PARAMS = 10;
  var PARAM_NONE = 0xff;
  var LAYERS = ['SYNTH', 'SYNTH_SHIFT', 'FX_1', 'FX_2', 'FX_3', 'FX_4'];
  var KNOBS = ['POSITION', 'SIZE', 'DENSITY', 'TEXTURE', 'BLEND'];
  var NUM_ENGINES = 5;
  var NUM_DX_BANKS = 8;           // 5 built-in + 3 user (setup area)
  var NUM_STRINGS_WAVES = 3;
  var CONFIG_MAGIC = 0x46433450;
  var CONFIG_VERSION = 5;
  var CONFIG_SIZE = 640;
  var CONFIG_CRC_AT = 636;
  var CONFIG_OFFSET = 0x200;
  var SECTOR_SIZE = 16384;
  var SETUP_AREA_END = 0x4000;
  var IMAGE_MAGIC = 0x4d493450;
  // v1.0 DX7 user banks in the setup area (config.h DxUserBankHeader).
  var NUM_DX_BUILT_IN = 5;
  var NUM_USER_BANKS = 3;
  var USER_BANKS_OFFSET = 0x600;
  var USER_BANK_DATA = 0x800;
  var USER_BANKS_MAGIC = 0x58443450;  // "P4DX"
  var BANK_SIZE = 4096;
  var BANK_NAME_SIZE = 28;

  function paramIndex(name) {
    if (name === null || name === undefined || name === 'NONE') return PARAM_NONE;
    var i = PARAMS.indexOf(name);
    if (i < 0) throw new Error('unknown parameter ' + name);
    return i;
  }

  // Python's round() is round-half-to-even; int(round(x * 255.0)).
  function roundHalfEven(x) {
    var f = Math.floor(x);
    var d = x - f;
    if (d > 0.5) return f + 1;
    if (d < 0.5) return f;
    return (f % 2 === 0) ? f : f + 1;
  }
  function u8(x) {
    return Math.max(0, Math.min(255, roundHalfEven(x * 255.0)));
  }

  var CRC_TABLE = (function () {
    var t = new Uint32Array(256);
    for (var n = 0; n < 256; ++n) {
      var c = n;
      for (var k = 0; k < 8; ++k) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
      t[n] = c >>> 0;
    }
    return t;
  })();

  // zlib.crc32(data, crc)
  function crc32(bytes, crc) {
    var c = (crc === undefined ? 0 : crc) ^ 0xffffffff;
    for (var i = 0; i < bytes.length; ++i) {
      c = CRC_TABLE[(c ^ bytes[i]) & 0xff] ^ (c >>> 8);
    }
    return (c ^ 0xffffffff) >>> 0;
  }

  function validateConfig(cfg) {
    var errors = [];
    if (cfg.tables.length !== 4) errors.push('4 chord tables needed');
    cfg.tables.forEach(function (t, ti) {
      if (t.chords.length !== 12) errors.push('table ' + (ti + 1) + ': 12 chords needed');
      t.chords.forEach(function (c, ci) {
        if (c.cents.length !== 4) errors.push('table ' + (ti + 1) + ' chord ' + (ci + 1) + ': 4 notes needed');
        c.cents.forEach(function (v) {
          if (!(v >= -2400 && v <= 4800) || Math.round(v) !== v) {
            errors.push('table ' + (ti + 1) + ' chord ' + (ci + 1) + ': notes must be whole cents from -2400 to 4800');
          }
        });
      });
    });
    if (cfg.note_values.length !== 12) errors.push('12 note values needed');
    cfg.note_values.forEach(function (nv) {
      if (!(nv.beats > 0 && nv.beats <= 65.535)) errors.push('note value ' + nv.name + ': beats out of range');
    });
    for (var s = 0; s < 4; ++s) {
      var e = cfg.slot_engine[s];
      if (!(e >= 0 && e < NUM_ENGINES)) errors.push('slot ' + (s + 1) + ': unknown engine');
      var sv = cfg.slot_values && cfg.slot_values[s];
      if (!sv) { errors.push('slot ' + (s + 1) + ': starting values missing'); continue; }
      for (var k = 0; k < NUM_SLOT_PARAMS; ++k) {
        if (!(sv[PARAMS[k]] >= 0 && sv[PARAMS[k]] <= 1)) errors.push('slot ' + (s + 1) + ': ' + PARAMS[k] + ' out of range');
      }
    }
    if (!cfg.slot_drone || cfg.slot_drone.length !== 4) errors.push('4 slot play modes needed');
    for (var s2 = 0; s2 < 4; ++s2) {
      var bank = cfg.slot_bank && cfg.slot_bank[s2];
      if (!(bank >= 0 && bank < NUM_DX_BANKS) || Math.round(bank) !== bank) errors.push('slot ' + (s2 + 1) + ': unknown DX7 bank');
      var wave = cfg.slot_wave && cfg.slot_wave[s2];
      if (!(wave >= 0 && wave < NUM_STRINGS_WAVES) || Math.round(wave) !== wave) errors.push('slot ' + (s2 + 1) + ': unknown Strings waveform');
      var strum = cfg.slot_strum && cfg.slot_strum[s2];
      if (!(strum >= 0 && strum <= 1)) errors.push('slot ' + (s2 + 1) + ': strum out of range');
    }
    if (!(cfg.root_at_noon >= 12 && cfg.root_at_noon <= 60)) errors.push('PITCH at noon: C0 to C4');
    LAYERS.forEach(function (l) {
      var row = cfg.layer_map[l];
      if (!row || row.length !== 5) { errors.push('screen ' + l + ': 5 knobs needed'); return; }
      row.forEach(function (p) { try { paramIndex(p); } catch (err) { errors.push(err.message); } });
    });
    if (cfg.cv_map.length !== 3) errors.push('3 CV targets needed');
    cfg.cv_map.forEach(function (p) { try { paramIndex(p); } catch (err) { errors.push(err.message); } });
    if (!(cfg.clock_ppqn >= 1 && cfg.clock_ppqn <= 96)) errors.push('clock pulses per beat: 1 to 96');
    var id = cfg.defaults_id || 0;
    if (!(id >= 0 && id <= 0xffff) || Math.round(id) !== id) errors.push('defaults id out of range');
    validateUserBanks(cfg, errors);
    return errors;
  }

  // The 640-byte flash block (CRC included); gen_config.pack_config().
  function packConfig(cfg) {
    var errors = validateConfig(cfg);
    if (errors.length) throw new Error(errors.join('; '));
    var buf = new ArrayBuffer(CONFIG_SIZE);
    var v = new DataView(buf);
    var b = new Uint8Array(buf);
    var o = 0;
    v.setUint32(o, CONFIG_MAGIC, true); o += 4;
    v.setUint16(o, cfg.version, true); o += 2;
    v.setUint16(o, CONFIG_SIZE, true); o += 2;
    cfg.tables.forEach(function (t) {
      t.chords.forEach(function (c) {
        c.cents.forEach(function (x) { v.setInt16(o, x, true); o += 2; });
      });
    });
    cfg.note_values.forEach(function (nv) {
      var milli = Math.max(1, Math.min(65535, roundHalfEven(nv.beats * 1000)));
      v.setUint16(o, milli, true); o += 2;
    });
    cfg.slot_engine.forEach(function (e) { b[o++] = e; });
    cfg.slot_values.forEach(function (sv) {
      for (var k = 0; k < NUM_SLOT_PARAMS; ++k) b[o++] = u8(sv[PARAMS[k]]);
    });
    cfg.slot_drone.forEach(function (d) { b[o++] = d ? 1 : 0; });
    LAYERS.forEach(function (l) {
      cfg.layer_map[l].forEach(function (p) { b[o++] = paramIndex(p); });
    });
    cfg.cv_map.forEach(function (p) { b[o++] = paramIndex(p); });
    b[o++] = cfg.chord_cv_mode;
    b[o++] = cfg.clock_ppqn;
    b[o++] = cfg.octave_lock_default;
    b[o++] = cfg.root_at_noon;
    b[o++] = u8(cfg.led_brightness);
    b[o++] = u8(cfg.output_level);
    b[o++] = cfg.voct_quantize;
    for (var i = 0; i < MAX_PARAMS; ++i) {
      b[o++] = i < PARAMS.length ? u8(cfg.param_default[PARAMS[i]]) : 0;
    }
    v.setUint16(o, cfg.defaults_id || 0, true); o += 2;
    cfg.slot_bank.forEach(function (x) { b[o++] = x; });
    cfg.slot_wave.forEach(function (x) { b[o++] = x; });
    cfg.slot_strum.forEach(function (x) { b[o++] = u8(x); });
    o += 86;  // reserved
    if (o !== CONFIG_CRC_AT) throw new Error('config layout: ' + o);
    v.setUint32(o, crc32(b.subarray(0, CONFIG_CRC_AT)), true);
    return b;
  }

  // A setup saved by the v0.8 page (format 3) brought to format 4: the shared
  // engine values go to every slot (timbre and character per slot as
  // before), the one play mode to every slot, the PITCH noon note stays C2
  // and glide is off. Returns a new object; format 4 setups pass unchanged.
  function upgradeConfig(cfg) {
    if (!cfg || cfg.version === CONFIG_VERSION) return cfg;
    if (cfg.version === 4) return upgrade4(cfg);
    if (cfg.version !== 3) throw new Error('setup format ' + cfg.version + ' is not supported');
    var c = JSON.parse(JSON.stringify(cfg));
    c.version = 4;
    c.slot_values = [0, 1, 2, 3].map(function (s) {
      var sv = {};
      for (var k = 0; k < NUM_SLOT_PARAMS; ++k) sv[PARAMS[k]] = cfg.param_default[PARAMS[k]];
      sv.TIMBRE = cfg.slot_timbre[s];
      sv.CHARACTER = cfg.slot_character[s];
      return sv;
    });
    c.slot_drone = [0, 1, 2, 3].map(function () { return cfg.drone_default ? 1 : 0; });
    c.root_at_noon = 36;
    c.param_default.GLIDE = 0;
    delete c.slot_timbre; delete c.slot_character; delete c.drone_default;
    return upgrade4(c);
  }

  // Format 4 (v0.9) to 5 (v1.0): the per-slot engine options start at their
  // v0.9 sound (first DX7 bank, saw strings, no strum).
  function upgrade4(cfg) {
    var c = JSON.parse(JSON.stringify(cfg));
    c.version = CONFIG_VERSION;
    c.slot_bank = [0, 0, 0, 0];
    c.slot_wave = [0, 0, 0, 0];
    c.slot_strum = [0, 0, 0, 0];
    return c;
  }

  // Checks a finalized image like the firmware's VerifyImage().
  function verifyImage(image) {
    if (image.length < CONFIG_OFFSET + CONFIG_SIZE + 16) return false;
    var v = new DataView(image.buffer, image.byteOffset, image.byteLength);
    var at = image.length - 16;
    var magic = v.getUint32(at, true), length = v.getUint32(at + 4, true);
    var crc = v.getUint32(at + 8, true), inverse = v.getUint32(at + 12, true);
    if (magic !== IMAGE_MAGIC || ((~inverse) >>> 0) !== crc || length !== at) return false;
    if (length < SETUP_AREA_END) return false;
    var c = crc32(image.subarray(0, CONFIG_OFFSET));
    c = crc32(image.subarray(SETUP_AREA_END, length), c);
    return c === crc;
  }

  // ---- DX7 user banks ------------------------------------------------------

  function b64ToBytes(s) {
    if (typeof atob === 'function') return Uint8Array.from(atob(s), function (c) { return c.charCodeAt(0); });
    return new Uint8Array(Buffer.from(s, 'base64'));
  }
  function bytesToB64(b) {
    if (typeof btoa === 'function') {
      var s = '';
      for (var i = 0; i < b.length; i += 8192) s += String.fromCharCode.apply(null, b.subarray(i, i + 8192));
      return btoa(s);
    }
    return Buffer.from(b).toString('base64');
  }

  // Keeps every parameter of a packed voice inside the DX7's ranges (some
  // banks on the internet hold 127 where the DX7 allows 99); returns the
  // number of values changed.
  function clampVoice(v) {
    var n = 0;
    function lim(i, max) { if (v[i] > max) { v[i] = max; ++n; } }
    function mask(i, m) { if (v[i] & ~m) { v[i] &= m; ++n; } }
    for (var op = 0; op < 6; ++op) {
      var b = op * 17;
      for (var i = 0; i <= 10; ++i) lim(b + i, 99);
      lim(b + 14, 99); lim(b + 16, 99);
      mask(b + 11, 0x0f); mask(b + 13, 0x1f); mask(b + 15, 0x3f);
      if (((v[b + 12] >> 3) & 0x0f) > 14) { v[b + 12] = (14 << 3) | (v[b + 12] & 7); ++n; }
      mask(b + 12, 0x7f);
    }
    for (var j = 102; j <= 109; ++j) lim(j, 99);
    mask(110, 0x1f); mask(111, 0x0f);
    for (var k = 112; k <= 115; ++k) lim(k, 99);
    mask(116, 0x7f); lim(117, 48);
    for (var c = 118; c < 128; ++c) if (v[c] < 32 || v[c] > 126) { v[c] = 32; ++n; }
    return n;
  }

  function voiceNames(body) {
    var names = [];
    for (var i = 0; i < 32; ++i) {
      var s = '';
      for (var c = 0; c < 10; ++c) s += String.fromCharCode(body[i * 128 + 118 + c]);
      names.push(s.replace(/\s+$/, ''));
    }
    return names;
  }

  // Reads a DX7 32-voice bank: a bulk dump (F0 43 0n 09 20 00, 4096 bytes,
  // checksum, F7) anywhere in the file, or the 4096 bytes alone. Returns
  // {data (base64), names, clamped}; throws with a readable reason.
  function parseSyx(bytes) {
    var body = null;
    for (var i = 0; i + 4104 <= bytes.length; ++i) {
      if (bytes[i] === 0xf0 && bytes[i + 1] === 0x43 && (bytes[i + 2] & 0xf0) === 0 &&
          bytes[i + 3] === 0x09 && bytes[i + 4] === 0x20 && bytes[i + 5] === 0x00) {
        var b = bytes.subarray(i + 6, i + 6 + BANK_SIZE), sum = 0;
        for (var j = 0; j < BANK_SIZE; ++j) sum += b[j];
        if (((-sum) & 0x7f) !== bytes[i + 6 + BANK_SIZE]) throw new Error('the bank\'s checksum is wrong (damaged file?)');
        body = new Uint8Array(b);
        break;
      }
    }
    if (!body && bytes.length === BANK_SIZE) body = new Uint8Array(bytes);
    if (!body) {
      if (bytes.length >= 6 && bytes[0] === 0xf0 && bytes[1] === 0x43 && bytes[3] === 0x00)
        throw new Error('that is a single-voice dump: a 32-voice bank (4104 bytes) is needed');
      throw new Error('no DX7 32-voice bank in this file (a 4104-byte .syx is expected)');
    }
    var clamped = 0;
    for (var v = 0; v < 32; ++v) clamped += clampVoice(body.subarray(v * 128, (v + 1) * 128));
    return { data: bytesToB64(body), names: voiceNames(body), clamped: clamped };
  }

  function validateUserBanks(cfg, errors) {
    if (cfg.user_banks === undefined) return;
    if (!Array.isArray(cfg.user_banks) || cfg.user_banks.length !== NUM_USER_BANKS) {
      errors.push('user_banks must list 3 banks (null when empty).');
      return;
    }
    cfg.user_banks.forEach(function (ub, i) {
      if (ub === null) return;
      if (typeof ub.name !== 'string' || typeof ub.data !== 'string') { errors.push('User bank ' + (i + 1) + ' is malformed.'); return; }
      try { if (b64ToBytes(ub.data).length !== BANK_SIZE) errors.push('User bank ' + (i + 1) + ' is not 4096 bytes.'); }
      catch (e) { errors.push('User bank ' + (i + 1) + ' is not valid base64.'); }
    });
  }

  // Writes the user banks into the setup area of an image (header at 0x600,
  // data at 0x800 + 4 KB each). With no user bank the area stays empty, as in
  // the factory image.
  function writeUserBanks(image, banks) {
    if (!banks || !banks.some(function (b) { return b; })) return;
    var h = new Uint8Array(108), v = new DataView(h.buffer);
    v.setUint32(0, USER_BANKS_MAGIC, true);
    v.setUint16(4, 1, true);
    v.setUint16(6, NUM_USER_BANKS, true);
    for (var u = 0; u < NUM_USER_BANKS; ++u) {
      var at = USER_BANK_DATA + u * BANK_SIZE, e = 8 + u * 32;
      var data = new Uint8Array(BANK_SIZE);
      if (banks[u]) {
        data = b64ToBytes(banks[u].data);
        for (var x = 0; x < 32; ++x) clampVoice(data.subarray(x * 128, (x + 1) * 128));
        v.setUint32(e, crc32(data), true);
        var nm = String(banks[u].name || ('User bank ' + (u + 1)));
        for (var c = 0; c < BANK_NAME_SIZE - 1 && c < nm.length; ++c) {
          var code = nm.charCodeAt(c);
          h[e + 4 + c] = code >= 32 && code < 127 ? code : 63;
        }
      }
      image.set(data, at);
    }
    v.setUint32(104, crc32(h.subarray(0, 104)), true);
    image.set(h, USER_BANKS_OFFSET);
  }

  // A copy of the finalized firmware image with a new config block (and the
  // setup's DX7 user banks).
  function patchImage(baseImage, cfg) {
    var image = new Uint8Array(baseImage);
    image.set(packConfig(cfg), CONFIG_OFFSET);
    writeUserBanks(image, cfg.user_banks);
    if (!verifyImage(image)) throw new Error('firmware image failed its check');
    return image;
  }

  // ---- QPSK flash WAV (stm32f4 target), qpsk_wav_encoder.py ----------------

  var SR = 48000, CARRIER = 6000, BIT_RATE = 12000, PACKET = 256;
  var SAMPLES_PER_SYMBOL = (SR / BIT_RATE | 0) * 2;  // 8
  var STM32F4_SECTORS = [0x08000000, 0x08004000, 0x08008000, 0x0800C000,
    0x08010000, 0x08020000, 0x08040000, 0x08060000, 0x08080000, 0x080A0000,
    0x080C0000, 0x080E0000];
  var APP_START = 0x08008000;
  // sin / cos of 2 pi k / 8 (48 kHz / 6 kHz carrier), exact: the same table
  // as qpsk_wav_encoder.py, so both produce identical bytes.
  var S = 0.7071067811865475;
  var SIN8 = [0.0, S, 1.0, S, 0.0, -S, -1.0, -S];
  var COS8 = [1.0, S, 0.0, -S, -1.0, -S, 0.0, S];

  function Encoder(totalSamplesHint) {
    this.sampleIndex = 0;
    this.samples = new Int16Array(totalSamplesHint);
    this.length = 0;
  }
  Encoder.prototype.grow = function (n) {
    if (this.length + n > this.samples.length) {
      var bigger = new Int16Array(Math.max(this.samples.length * 2, this.length + n));
      bigger.set(this.samples.subarray(0, this.length));
      this.samples = bigger;
    }
  };
  Encoder.prototype.zeros = function (n) {
    this.grow(n);
    this.length += n;  // Int16Array starts zeroed
  };
  // Symbols (0..3) -> samples; numpy's float64 math, truncation to int16.
  Encoder.prototype.symbols = function (symbols) {
    var n = symbols.length * SAMPLES_PER_SYMBOL;
    this.grow(n);
    var out = this.samples, at = this.length, base = this.sampleIndex;
    for (var s = 0; s < symbols.length; ++s) {
      var sym = symbols[s];
      var q = (2 * (sym % 2) - 1) / Math.sqrt(2.0);
      var i = (2 * ((sym / 2) | 0) - 1) / Math.sqrt(2.0);
      for (var k = 0; k < SAMPLES_PER_SYMBOL; ++k) {
        var phase = (s * SAMPLES_PER_SYMBOL + k + base) % 8;
        var x = q * SIN8[phase] + i * COS8[phase];
        if (x > 1.0) x = 1.0; else if (x < -1.0) x = -1.0;
        out[at++] = Math.trunc(x * 32767);
      }
    }
    this.length = at;
    this.sampleIndex += n;
  };
  Encoder.prototype.blank = function (duration) {
    var n = Math.trunc(duration * BIT_RATE / 8) * 4;
    this.symbols(new Uint8Array(n));
  };
  Encoder.prototype.packet = function (data) {
    var padded = new Uint8Array(PACKET);
    padded.fill(0xff);
    padded.set(data);
    var crc = crc32(padded);
    var bytes = [0, 0, 0, 0, 0, 0, 0, 0, 0x99, 0x99, 0x99, 0x99, 0xcc, 0xcc, 0xcc, 0xcc];
    for (var j = 0; j < PACKET; ++j) bytes.push(padded[j]);
    bytes.push(crc >>> 24, (crc >>> 16) & 0xff, (crc >>> 8) & 0xff, crc & 0xff);
    var symbols = new Uint8Array(bytes.length * 4);
    for (var b = 0; b < bytes.length; ++b) {
      symbols[4 * b] = (bytes[b] >> 6) & 3;
      symbols[4 * b + 1] = (bytes[b] >> 4) & 3;
      symbols[4 * b + 2] = (bytes[b] >> 2) & 3;
      symbols[4 * b + 3] = bytes[b] & 3;
    }
    this.symbols(symbols);
  };
  // encoder.code(block, page_size=16384, blank_duration=pause)
  Encoder.prototype.code = function (data, pageSize, pause) {
    var length = data.length;
    if (length % pageSize !== 0) length += pageSize - (length % pageSize);
    var padded = new Uint8Array(length);
    padded.fill(0xff);
    padded.set(data);
    var written = 0;
    for (var offset = 0; offset < length; offset += PACKET) {
      this.packet(padded.subarray(offset, offset + PACKET));
      if (++written === (pageSize / PACKET | 0)) {
        this.blank(pause);
        written = 0;
      }
    }
  };

  function wavFile(samples, length) {
    var bytes = length * 2;
    var out = new Uint8Array(44 + bytes);
    var v = new DataView(out.buffer);
    var tag = function (o, s) { for (var i = 0; i < 4; ++i) out[o + i] = s.charCodeAt(i); };
    tag(0, 'RIFF'); v.setUint32(4, 36 + bytes, true); tag(8, 'WAVE'); tag(12, 'fmt ');
    v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
    v.setUint32(24, SR, true); v.setUint32(28, SR * 2, true);
    v.setUint16(32, 2, true); v.setUint16(34, 16, true);
    tag(36, 'data'); v.setUint32(40, bytes, true);
    var pcm = new Int16Array(out.buffer, 44, length);
    pcm.set(samples.subarray(0, length));
    return out;
  }

  // The flash WAV for an application image (all of it, or only the first
  // 16 KB sector for a quick flash). Returns the .wav bytes.
  function encodeWav(image, options) {
    var data = (options && options.quick) ? image.subarray(0, SECTOR_SIZE) : image;
    var enc = new Encoder(Math.ceil(data.length * 4.6 * 8) + 2000000);
    enc.zeros(SR);        // code_intro: 1 s of silence...
    enc.blank(1.0);       // ...and 1 s of carrier
    for (var x = 0; x < data.length; x += SECTOR_SIZE) {
      var address = APP_START + x;
      var pause = STM32F4_SECTORS.indexOf(address) >= 0 ? 3.5 : 0.2;
      enc.code(data.subarray(x, x + SECTOR_SIZE), SECTOR_SIZE, pause);
    }
    enc.blank(5.0);       // outro: the bootloader sees the end of transmission
    return wavFile(enc.samples, enc.length);
  }

  function wavSeconds(wav) {
    return (wav.length - 44) / 2 / SR;
  }

  var api = {
    PARAMS: PARAMS, LAYERS: LAYERS, KNOBS: KNOBS, NUM_SLOT_PARAMS: NUM_SLOT_PARAMS,
    CONFIG_VERSION: CONFIG_VERSION, CONFIG_OFFSET: CONFIG_OFFSET,
    CONFIG_SIZE: CONFIG_SIZE, SECTOR_SIZE: SECTOR_SIZE,
    crc32: crc32, u8: u8, validateConfig: validateConfig, packConfig: packConfig,
    upgradeConfig: upgradeConfig,
    verifyImage: verifyImage, patchImage: patchImage, encodeWav: encodeWav,
    wavSeconds: wavSeconds,
    NUM_DX_BUILT_IN: NUM_DX_BUILT_IN, NUM_USER_BANKS: NUM_USER_BANKS,
    parseSyx: parseSyx, voiceNames: voiceNames, b64ToBytes: b64ToBytes,
    writeUserBanks: writeUserBanks
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.Poly4Flash = api;
})(this);
