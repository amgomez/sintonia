"""Prueba sin navegador del modo ADS-B: pasa a ADS-B, da (o no) la posición del receptor, se suscribe a sus módulos,
escucha unos segundos y resume lo que llega (aviones, mensajes, pulsos, tráfico y caudal por módulo).
Uso: python3 -I prueba_adsb.py PUERTO [SEGUNDOS] [LAT,LON]
Con la grabación de genera_adsb.cpp y la referencia 40.4,-3.7 deben salir los cuatro aviones, el de tierra con posición."""
import base64, json, os, socket, struct, sys, time

HOST = "127.0.0.1"
PUERTO = int(sys.argv[1]) if len(sys.argv) > 1 else 8019
SEGUNDOS = float(sys.argv[2]) if len(sys.argv) > 2 else 15
REF = [float(x) for x in sys.argv[3].split(",")] if len(sys.argv) > 3 else None
MODULOS = "adsb.resumen,adsb.aviones,adsb.mensajes,adsb.pulsos,adsb.trafico"


def conectar():
    s = socket.create_connection((HOST, PUERTO))
    clave = base64.b64encode(os.urandom(16)).decode()
    s.sendall((f"GET /ws HTTP/1.1\r\nHost: {HOST}:{PUERTO}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               f"Sec-WebSocket-Key: {clave}\r\nSec-WebSocket-Version: 13\r\nOrigin: http://{HOST}:{PUERTO}\r\n\r\n").encode())
    cab = b""
    while b"\r\n\r\n" not in cab:
        cab += s.recv(1)
    assert b"101" in cab.split(b"\r\n")[0], cab
    return s


def exacto(s, n):
    b = b""
    while len(b) < n:
        t = s.recv(n - len(b))
        if not t:
            raise EOFError
        b += t
    return b


def trama(s):
    b0, b1 = exacto(s, 2)
    n = b1 & 0x7F
    if n == 126:
        n = struct.unpack(">H", exacto(s, 2))[0]
    elif n == 127:
        n = struct.unpack(">Q", exacto(s, 8))[0]
    return b0 & 0x0F, exacto(s, n)


def enviar(s, o):
    d = json.dumps(o).encode()
    m = os.urandom(4)
    cab = bytes([0x81, 0x80 | len(d)]) if len(d) < 126 else bytes([0x81, 0x80 | 126]) + struct.pack(">H", len(d))
    s.sendall(cab + m + bytes(b ^ m[i % 4] for i, b in enumerate(d)))


def modulo(d):
    li, lj = struct.unpack_from("<HI", d, 2)
    ident = d[8:8 + li].decode()
    j = json.loads(d[8 + li:8 + li + lj].decode())
    p = (8 + li + lj + 3) & ~3
    bloques = {}
    while p + 12 <= len(d):
        b, tipo, ancho, alto, _, n = struct.unpack_from("<BBHHHI", d, p)
        p += 12
        bloques[b] = (tipo, ancho, alto, n)
        p = (p + n + 3) & ~3
    return ident, j, bloques


s = conectar()
estado = None
s.settimeout(3)
while estado is None:
    op, d = trama(s)
    if op == 1:
        o = json.loads(d)
        if o.get("t") == "estado":
            estado = o
if estado["modo"] != "adsb":
    enviar(s, {"c": "modo", "v": "adsb"})
enviar(s, {"c": "modulos", "v": MODULOS})
enviar(s, {"c": "adsbReceptor", "lat": REF[0], "lon": REF[1]} if REF else {"c": "adsbReceptor"})
bytes_mod, cuentas, ultimo, mensajes, pulsos = {}, {}, {}, {}, []
fin = time.time() + SEGUNDOS
s.settimeout(0.5)
while time.time() < fin:
    try:
        op, d = trama(s)
    except socket.timeout:
        continue
    if op == 1:
        o = json.loads(d)
        if o.get("t") == "estado":
            estado = o
    elif op == 2 and d[0] == 5:
        ident, j, bl = modulo(d)
        cuentas[ident] = cuentas.get(ident, 0) + 1
        bytes_mod[ident] = bytes_mod.get(ident, 0) + len(d)
        ultimo[ident] = (j, bl)
        if ident == "adsb.mensajes":
            for m in j["lista"]:
                mensajes[m["n"]] = m
        if ident == "adsb.pulsos":
            pulsos.append(j)
print(f"modo {estado['modo']} · fuente {estado['fuente']} · fs {estado['fs'] / 1e6:.1f} Msps · centro {estado['fc'] / 1e6:.3f} MHz")
for k in sorted(cuentas):
    print(f"  {k:15s} {cuentas[k]:4d} mensajes  {bytes_mod[k] / SEGUNDOS / 1000:7.1f} KB/s")
r = ultimo.get("adsb.resumen", ({}, {}))[0]
print("resumen:", {k: r.get(k) for k in ("fs", "spc", "suelo", "umbral", "aviones", "conPosicion", "receptor", "mensajes",
                                         "limpios", "corregidos", "porDireccion", "commB", "globales", "locales")})
for a in ultimo.get("adsb.aviones", ({"aviones": []}, {}))[0]["aviones"]:
    pos = f"{a['lat']:.4f}, {a['lon']:.4f} ({a['tipoPos']})" if "lat" in a else "—"
    print(f"  {a['icao']} {a.get('vuelo', ''):8s} alt {a.get('alt', '—')} squawk {a.get('squawk', '—')} gs {a.get('gs', '—')} "
          f"pos {pos} bds {a.get('bds', '')} tierra {a['tierra']}")
tipos = {}
for m in mensajes.values():
    tipos[m["paridad"]] = tipos.get(m["paridad"], 0) + 1
print(f"mensajes distintos recibidos: {len(mensajes)} · por paridad {tipos}")
if pulsos:
    p = pulsos[-1]
    b = ultimo["adsb.pulsos"][1]
    print(f"pulsos: {len(pulsos)} capturas · la última DF{p['df']} {p['hex']} {p['paridad']} síndrome {p['sindrome']} · "
          f"{b[60][1]} muestras, {b[61][1]} confianzas")
t = ultimo.get("adsb.trafico", ({}, {}))[1]
print("tráfico: bloques", sorted(t.keys()))
