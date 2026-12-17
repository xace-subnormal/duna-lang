# Genera los .wav de prueba de packages/engine/wav.duna: un archivo por formato, con muestras
# conocidas. Uso: python3 generar.py tests/engine/wav
import struct, sys

d = sys.argv[1]

def chunk(tag, data):
    pad = b'\0' if len(data) % 2 else b''
    return tag + struct.pack('<I', len(data)) + data + pad

def wav(name, code, ch, rate, bits, frames, extra=b'', extensible=False):
    align = ch * bits // 8
    fmt = struct.pack('<HHIIHH', 0xfffe if extensible else code, ch, rate, rate * align, align, bits)
    if extensible:
        guid = struct.pack('<H', code) + b'\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71'
        fmt += struct.pack('<HHI', 22, bits, 0) + guid
    body = b'WAVE' + chunk(b'fmt ', fmt) + extra + chunk(b'data', frames)
    open(f'{d}/{name}.wav', 'wb').write(b'RIFF' + struct.pack('<I', len(body)) + body)

wav('u8', 1, 1, 8000, 8, bytes([128, 192, 64, 255, 0]))
wav('s16', 1, 2, 44100, 16, struct.pack('<6h', 0, 16384, -16384, 32767, -32768, 1))
wav('s24', 1, 1, 96000, 24, b''.join(x.to_bytes(3, 'little', signed=True) for x in [0, 4194304, -4194304, -8388608]))
wav('s32', 1, 1, 48000, 32, struct.pack('<3i', 1073741824, -2147483648, 0))
wav('f32', 3, 2, 22050, 32, struct.pack('<4f', 0.25, -0.75, 1.0, -1.5))
wav('cuatro', 1, 4, 44100, 16, struct.pack('<8h', 100, 200, 300, 400, -100, -200, -300, -400), extensible=True)
# un trozo LIST de largo impar antes de los datos
wav('lista', 1, 1, 11025, 16, struct.pack('<2h', 8192, -8192), extra=chunk(b'LIST', b'INFOabc'))
open(f'{d}/roto.wav', 'wb').write(b'RIFF\x10\x00\x00\x00WAVEfmt \x10\x00\x00\x00\x01\x00')
wav('adpcm', 2, 1, 8000, 4, b'\x00\x00')
