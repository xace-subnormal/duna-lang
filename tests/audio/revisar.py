# Revisa lo que el driver disk de SDL escribió (reales de 32 bits, estéreo, 44 100 Hz).
#   revisar.py continuo archivo.raw hz   un tono de hz sin silencios ni saltos
#   revisar.py lados archivo.raw         la primera mitad suena a la izquierda y la segunda a la derecha,
#                                        con 1/3 del volumen (con tolerancia: 0,11 a 0,12)
import sys
import numpy as np

modo, ruta = sys.argv[1], sys.argv[2]
x = np.fromfile(ruta, dtype='<f4').reshape(-1, 2)
fs = 44100

def sonando(a):
    # desde la primera hasta la última muestra que no es silencio
    i = np.nonzero(np.abs(a) > 1e-3)[0]
    return (i[0], i[-1] + 1) if len(i) else (0, 0)

if modo == 'continuo':
    hz = float(sys.argv[3])
    l = x[:, 0]
    a, b = sonando(l)
    s = l[a:b]
    # silencios: ventanas de 5 ms casi mudas en medio del tono
    w = int(fs * 0.005)
    rms = np.sqrt(np.convolve(s * s, np.ones(w) / w, mode='valid'))
    mudo = int(np.sum(rms < 0.05))
    # saltos: la diferencia segunda de un seno de amplitud 0,5 no pasa de 0,5·(2πf/fs)²
    d2 = np.abs(np.diff(s, 2))
    limite = 0.5 * (2 * np.pi * hz / fs) ** 2
    saltos = int(np.sum(d2 > limite + 0.02))
    # el tono es el que se pidió: cruces por cero
    cruces = np.sum((s[:-1] < 0) & (s[1:] >= 0)) / (len(s) / fs)
    print(f'duración {len(s) / fs:.1f} s, ventanas mudas {mudo}, saltos {saltos}, frecuencia {cruces:.0f} Hz, '
          f'canales iguales {np.allclose(x[:, 0], x[:, 1])}')
else:
    a, b = sonando(x[:, 0] + x[:, 1])
    m = (a + b) // 2
    def energia(seg): return np.sqrt(np.mean(seg ** 2, axis=0))
    i1, d1 = energia(x[a:m])
    i2, d2 = energia(x[m:b])
    # un tono de amplitud 0,5 a 1/3 del volumen: 0,5 / 3 / √2 ≈ 0,118 de energía
    def nivel(e): return '≈ 1/3' if 0.11 <= e <= 0.12 else '0' if e < 0.005 else f'{e:.3f} (fuera de lo esperado)'
    print(f'primera mitad: izquierda {nivel(i1)}, derecha {nivel(d1)}; '
          f'segunda mitad: izquierda {nivel(i2)}, derecha {nivel(d2)}')
