#!/usr/bin/env python3
# Python 3 port of Mutable Instruments' stm_audio_bootloader/qpsk/encoder.py
# + audio_stream_writer.py (MIT, Emilie Gillet), merged into one file.
#
# Behaviour is identical to the Python 2 original. Py2 -> Py3 fixes:
#   * integer division: symbol_stream / 2, sr / br * 2, page_size / packet_size
#     are integer ops in Py2 and MUST stay integer (// here); a float division
#     on the symbol stream silently produces a corrupt (unflashable) WAV.
#   * str -> bytes for firmware data, padding and the RIFF header.
#   * xrange -> range, file() -> open(), 1664525L -> 1664525.
#
# Poly-4 change: when the carrier period is exactly 8 samples (48 kHz / 6 kHz,
# the Clouds setting), the carrier comes from an exact 8-step table instead of
# numpy.sin/cos of a growing phase. The waveform is the same (to 1 LSB at the
# peaks), free of large-argument phase drift, and bit-reproducible on any
# machine, including the browser configurator (poly4/configurator).
#
# Clouds usage (same parameters as `make -f clouds/makefile wav`):
#   python3 qpsk_wav_encoder.py -t stm32f4 -s 48000 -b 12000 -c 6000 -p 256 build/clouds/clouds.bin

import logging
import optparse
import struct
import sys
import zlib

import numpy


class AudioStreamWriter(object):
  """Streaming mono/stereo PCM .wav writer (rewrites header on each append)."""

  def __init__(self, file_name, sample_rate, bitdepth=16, num_channels=1):
    self._sample_rate = sample_rate
    self._bitdepth = bitdepth
    self._num_channels = num_channels
    self._f = open(file_name, 'wb')
    self._num_bytes = 0
    self._write_header(False)

  @staticmethod
  def quantize(signal, bitdepth):
    scaled = numpy.array(signal, dtype=float)
    if numpy.abs(scaled).max() > 1.0:
      logging.warning('Some samples will be clipped.')
      scaled = numpy.clip(scaled, -1.0, 1.0)
    if bitdepth == 8:
      return numpy.array((scaled + 1.0) * 127.0, dtype=numpy.uint8)
    scale = (1 << (bitdepth - 1)) - 1
    # Truncation toward zero, as numpy.array(..., dtype=int16) did in Py2.
    return numpy.array(scaled * scale, dtype='<i%d' % (bitdepth // 8))

  def _write_header(self, restore_position):
    f = self._f
    total_size = 4 + 8 + 16 + 8 + self._num_bytes
    current_position = f.tell()
    f.seek(0)
    f.write(b'RIFF')
    f.write(struct.pack('<L', total_size))
    f.write(b'WAVEfmt ')
    byte_rate = self._sample_rate * self._num_channels * (self._bitdepth // 8)
    block_align = self._num_channels * (self._bitdepth // 8)
    f.write(struct.pack('<LHHLLHH', 16, 1, self._num_channels,
                        self._sample_rate, byte_rate, block_align,
                        self._bitdepth))
    f.write(b'data')
    f.write(struct.pack('<L', self._num_bytes))
    if restore_position:
      f.seek(current_position)

  def append(self, signal):
    if signal.dtype == numpy.uint8 or signal.dtype == numpy.int16:
      scaled = signal
    else:
      scaled = self.quantize(signal, self._bitdepth)
    scaled.tofile(self._f)
    self._num_bytes += scaled.nbytes
    self._write_header(True)

  def close(self):
    self._f.close()


class Scrambler(object):

  def __init__(self, seed=0):
    self._state = seed

  def scramble(self, data):
    out = bytearray(data)
    for index in range(len(out)):
      out[index] ^= (self._state >> 24)
      self._state = (self._state * 1664525 + 1013904223) & 0xffffffff
    return bytes(out)


class QpskEncoder(object):

  def __init__(self, sample_rate=48000, carrier_frequency=2000,
               bit_rate=8000, packet_size=256, scramble=False):
    period = sample_rate / carrier_frequency
    symbol_time = sample_rate / (bit_rate / 2)
    assert (symbol_time % period == 0) or (period % symbol_time == 0)
    assert (sample_rate % carrier_frequency) == 0
    assert (sample_rate % bit_rate) == 0
    self._sr = sample_rate
    self._br = bit_rate
    self._carrier_frequency = carrier_frequency
    self._sample_index = 0
    self._packet_size = packet_size
    self._scrambler = Scrambler(0) if scramble else None

  @staticmethod
  def _upsample(x, factor):
    return numpy.tile(x.reshape(len(x), 1), (1, factor)).ravel()

  def _encode_qpsk(self, symbol_stream):
    ratio = self._sr // self._br * 2                      # Py2 int division
    symbol_stream = numpy.array(symbol_stream, dtype=int)
    bitstream_even = 2 * self._upsample(symbol_stream % 2, ratio) - 1
    bitstream_odd = 2 * self._upsample(symbol_stream // 2, ratio) - 1  # Py2 int division
    return bitstream_even / numpy.sqrt(2.0), bitstream_odd / numpy.sqrt(2.0)

  # sin / cos of 2 pi k / 8, exact to the last bit (s = 1 / sqrt(2)).
  _S = 0.7071067811865475
  _SIN8 = numpy.array([0.0, _S, 1.0, _S, 0.0, -_S, -1.0, -_S])
  _COS8 = numpy.array([1.0, _S, 0.0, -_S, -1.0, -_S, 0.0, _S])

  def _modulate(self, q_mod, i_mod):
    num_samples = len(q_mod)
    if self._sr == 8 * self._carrier_frequency:
      k = (numpy.arange(num_samples) + self._sample_index) % 8
      self._sample_index += num_samples
      return q_mod * self._SIN8[k] + i_mod * self._COS8[k]
    t = (numpy.arange(0.0, num_samples) + self._sample_index) / self._sr
    self._sample_index += num_samples
    phase = 2 * numpy.pi * self._carrier_frequency * t
    return q_mod * numpy.sin(phase) + i_mod * numpy.cos(phase)

  def _encode(self, symbol_stream):
    return self._modulate(*self._encode_qpsk(symbol_stream))

  def _code_blank(self, duration):
    num_zeros = int(duration * self._br / 8) * 4
    return self._encode(numpy.zeros(num_zeros, dtype=int))

  def _code_packet(self, data):
    assert len(data) <= self._packet_size
    if len(data) != self._packet_size:
      data = data + b'\xff' * (self._packet_size - len(data))
    if self._scrambler:
      data = self._scrambler.scramble(data)
    crc = zlib.crc32(data) & 0xffffffff
    # 8x 0 for the PLL ; 4x 0x99 for the edge detector ; 4x 0xcc for syncing
    preamble = [0] * 8 + [0x99] * 4 + [0xcc] * 4
    crc_bytes = [crc >> 24, (crc >> 16) & 0xff, (crc >> 8) & 0xff, crc & 0xff]
    symbol_stream = []
    for byte in preamble + list(data) + crc_bytes:
      symbol_stream += [(byte >> 6) & 3, (byte >> 4) & 3, (byte >> 2) & 3, byte & 3]
    return self._encode(symbol_stream)

  def code_intro(self):
    yield numpy.zeros(1 * self._sr)
    yield self._code_blank(1.0)

  def code_outro(self, duration=1.0):
    yield self._code_blank(duration)

  def code(self, data, page_size=1024, blank_duration=0.06):
    if len(data) % page_size != 0:
      data = data + b'\xff' * (page_size - (len(data) % page_size))
    offset = 0
    remaining_bytes = len(data)
    num_packets_written = 0
    while remaining_bytes:
      size = min(remaining_bytes, self._packet_size)
      yield self._code_packet(data[offset:offset + size])
      num_packets_written += 1
      if num_packets_written == page_size // self._packet_size:  # Py2 int division
        yield self._code_blank(blank_duration)
        num_packets_written = 0
      remaining_bytes -= size
      offset += size


STM32F4_SECTOR_BASE_ADDRESS = [
  0x08000000, 0x08004000, 0x08008000, 0x0800C000, 0x08010000, 0x08020000,
  0x08040000, 0x08060000, 0x08080000, 0x080A0000, 0x080C0000, 0x080E0000]
PAGE_SIZE = {'stm32f1': 1024, 'stm32f3': 2048}
PAUSE = {'stm32f1': 0.06, 'stm32f3': 0.15}
STM32F4_BLOCK_SIZE = 16384
STM32F4_APPLICATION_START = 0x08008000


def main():
  parser = optparse.OptionParser()
  parser.add_option('-k', '--scramble', dest='scramble', action='store_true', default=False)
  parser.add_option('-s', '--sample_rate', dest='sample_rate', type='int', default=48000)
  parser.add_option('-c', '--carrier_frequency', dest='carrier_frequency', type='int', default=6000)
  parser.add_option('-b', '--baud_rate', dest='baud_rate', type='int', default=12000)
  parser.add_option('-p', '--packet_size', dest='packet_size', type='int', default=256)
  parser.add_option('-o', '--output_file', dest='output_file', default=None, metavar='FILE')
  parser.add_option('-t', '--target', dest='target', default='stm32f1', metavar='TARGET')
  options, args = parser.parse_args()

  if len(args) != 1:
    logging.fatal('Specify one, and only one firmware .bin file!')
    sys.exit(1)
  if options.target not in ['stm32f1', 'stm32f3', 'stm32f4']:
    logging.fatal('Unknown target: %s' % options.target)
    sys.exit(2)
  with open(args[0], 'rb') as f:
    data = f.read()

  output_file = options.output_file
  if not output_file:
    output_file = args[0].replace('.bin', '.wav') if '.bin' in args[0] else args[0] + '.wav'

  encoder = QpskEncoder(options.sample_rate, options.carrier_frequency,
                        options.baud_rate, options.packet_size, options.scramble)
  writer = AudioStreamWriter(output_file, options.sample_rate, 16, 1)

  for block in encoder.code_intro():
    writer.append(block)

  blank_duration = 1.0
  if options.target in PAGE_SIZE:
    for block in encoder.code(data, PAGE_SIZE[options.target], PAUSE[options.target]):
      if len(block):
        writer.append(block)
  elif options.target == 'stm32f4':
    for x in range(0, len(data), STM32F4_BLOCK_SIZE):
      address = STM32F4_APPLICATION_START + x
      block = data[x:x + STM32F4_BLOCK_SIZE]
      pause = 3.5 if address in STM32F4_SECTOR_BASE_ADDRESS else 0.2
      for chunk in encoder.code(block, STM32F4_BLOCK_SIZE, pause):
        if len(chunk):
          writer.append(chunk)
    blank_duration = 5.0
  for block in encoder.code_outro(blank_duration):
    writer.append(block)
  writer.close()


if __name__ == '__main__':
  main()
