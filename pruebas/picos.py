"""Rayas más altas del espectro de banda ancha en AM, para buscar portadoras. Uso: picos.py PUERTO FS F [N]"""
import importlib.util, json, struct, sys, time
spec = importlib.util.spec_from_file_location("pm", __file__.replace("picos.py", "prueba_modulos.py"))
src = open(spec.origin).read().split("\ns = conectar()")[0]
pm = {}
exec(compile(src, spec.origin, "exec"), pm)
puerto, fs, f = int(sys.argv[1]), float(sys.argv[2]), float(sys.argv[3])
n = int(sys.argv[4]) if len(sys.argv) > 4 else 12
s = pm["conectar"]()
pm["enviar"](s, {"c": "modulos", "v": "am.resumen"})
pm["enviar"](s, {"c": "modo", "v": "am"})
pm["enviar"](s, {"c": "fs", "v": fs})
pm["enviar"](s, {"c": "sintonizar", "f": f})
fin, ultimo, est = time.time() + 6, None, None
while time.time() < fin:
    op, d = pm["trama"](s)
    if op == 1:
        o = json.loads(d)
        if o.get("t") == "estado":
            est = o
    elif d[0] == 2:
        ultimo = d
nb, fc, fsp = struct.unpack_from("<Idd", ultimo, 4)
suave = struct.unpack_from(f"<{nb}h", ultimo, 32 + 2 * nb)
v = [x / 100 for x in suave]
orden = sorted(v)
suelo = orden[len(v) // 2]
picos = [k for k in range(1, nb - 1) if v[k] >= v[k - 1] and v[k] >= v[k + 1] and v[k] > suelo + 10]
picos.sort(key=lambda k: -v[k])
print(f"centro {fc/1e6:.3f} MHz · fs {fsp/1e6:.1f} Msps · suelo {suelo:.1f} dBFS · VGA {est['vga']} LNA {est['lna']} · pico ADC {est['frontal']['picoADC']}")
for k in picos[:n]:
    print(f"   {(fc - fsp / 2 + (k + 0.5) * fsp / nb) / 1e6:10.4f} MHz  {v[k]:6.1f} dBFS  (+{v[k] - suelo:.0f} dB)")
s.close()
