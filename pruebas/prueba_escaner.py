"""Prueba sin navegador de la FM estrecha y el escáner. Uso: prueba_escaner.py PUERTO MODO F LISTA [SEGUNDOS]
Sintoniza F en MODO (am o nfm) y da su resumen; luego escanea LISTA y cuenta qué pasa cada cuarto de segundo."""
import importlib.util, json, struct, sys, time
origen = __file__.replace("prueba_escaner.py", "prueba_modulos.py")
pm = {}
argv, sys.argv = sys.argv, sys.argv[:2]   # prueba_modulos lee sus argumentos al cargarse
exec(compile(open(origen).read().split("\ns = conectar()")[0], origen, "exec"), pm)
sys.argv = argv
puerto, modo, f, lista = int(sys.argv[1]), sys.argv[2], float(sys.argv[3]), sys.argv[4]
segundos = float(sys.argv[5]) if len(sys.argv) > 5 else 12
s = pm["conectar"]()
mods = {"nfm": "nfm.resumen,nfm.canal,nfm.discriminador,nfm.subtono,nfm.deriva", "am": "am.resumen,am.canal"}[modo]
pm["enviar"](s, {"c": "modulos", "v": mods})
pm["enviar"](s, {"c": "audio", "v": True})
pm["enviar"](s, {"c": "modo", "v": modo})
pm["enviar"](s, {"c": "sintonizar", "f": f})
c, res, est, au, fsa = pm["escuchar"](s, 4)
print("mensajes:", c)
if res:
    print("resumen:", {k: res.get(k) for k in ("frecuencia", "nivelDB", "quieting", "abierto", "desvioHz", "ppmReloj",
                                               "desvPicoHz", "subtono", "desvSubtonoHz", "enganchado", "cnrDB")})
pm["enviar"](s, {"c": "escanerLista", "nombre": lista})
pm["enviar"](s, {"c": "escaner", "v": True})
fin, antes, abierto = time.time() + segundos, None, None
s.settimeout(0.3)
t0 = time.time()
while time.time() < fin:
    try:
        op, d = pm["trama"](s)
    except Exception:
        continue
    if op != 1:
        if d[0] == 5:
            li, lj = struct.unpack_from("<HI", d, 2)
            if d[8:8 + li].decode().endswith(".resumen"):
                r = json.loads(d[8 + li:8 + li + lj])
                if r.get("abierto") or r.get("enganchado"):
                    abierto = r
        continue
    o = json.loads(d)
    if o.get("t") != "estado":
        continue
    e = o["escaner"]
    a = e["ahora"]
    linea = (f"{time.time() - t0:5.1f} s · fc {o['fc'] / 1e6:.3f} · f {o['frecuencia'] / 1e6:.5f} · "
             f"{'escanea' if e['activo'] else 'parado'} · ventana {a.get('ventana', '?')}/{a.get('ventanas', '?')} · "
             f"en ventana {a.get('enVentana', '?')} · actual {a['actual']['f'] / 1e6 if a.get('actual') else '—'} · "
             f"excluidos {a.get('excluidos', 0)}")
    if linea[8:] != antes:
        antes = linea[8:]
        linea += f" · activos {[round(x['f'] / 1e6, 5) for x in a.get('activos', [])][:6]}"
        print(linea)
        if abierto:
            print("        abierta:", {k: abierto.get(k) for k in ("frecuencia", "quieting", "desvioHz", "desvPicoHz",
                                                                    "subtono", "desvSubtonoHz", "nivelDB", "cnrDB")})
            abierto = None
pm["enviar"](s, {"c": "escaner", "v": False})
s.close()
