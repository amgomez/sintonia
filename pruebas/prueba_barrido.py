"""Prueba del modo barrido sin navegador: pasa a barrido, fija un rango y una resolución, recoge pasadas y resume.

python3 -I pruebas/prueba_barrido.py PUERTO DESDE HASTA N SEGUNDOS [PICOS]
Da la duración de las pasadas, los bins, el caudal y, con PICOS, las rayas que más destacan de la mediana (frecuencia
del bin más alto de cada una), para comparar con lo que se conoce del sitio (emisoras de FM, VOR…).
"""
import base64, json, math, os, socket, struct, sys, time

puerto, desde, hasta, n, segundos = int(sys.argv[1]), float(sys.argv[2]), float(sys.argv[3]), int(sys.argv[4]), float(sys.argv[5])
picos = int(sys.argv[6]) if len(sys.argv) > 6 else 0
HOST = "127.0.0.1"


def conectar():
    s = socket.create_connection((HOST, puerto))
    clave = base64.b64encode(os.urandom(16)).decode()
    s.sendall((f"GET /ws HTTP/1.1\r\nHost: {HOST}:{puerto}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               f"Sec-WebSocket-Key: {clave}\r\nSec-WebSocket-Version: 13\r\nOrigin: http://{HOST}:{puerto}\r\n\r\n").encode())
    cab = b""
    while b"\r\n\r\n" not in cab:
        cab += s.recv(1)
    assert b"101" in cab.split(b"\r\n")[0], cab
    return s


def leer_exacto(s, n):
    b = b""
    while len(b) < n:
        t = s.recv(n - len(b))
        if not t:
            raise EOFError
        b += t
    return b


def leer_trama(s):
    b0, b1 = leer_exacto(s, 2)
    op, n = b0 & 0x0F, b1 & 0x7F
    if n == 126:
        n = struct.unpack(">H", leer_exacto(s, 2))[0]
    elif n == 127:
        n = struct.unpack(">Q", leer_exacto(s, 8))[0]
    return op, leer_exacto(s, n)


def enviar(s, obj):
    datos = json.dumps(obj).encode()
    m = os.urandom(4)
    s.sendall(bytes([0x81, 0x80 | len(datos)]) + m + bytes(b ^ m[i % 4] for i, b in enumerate(datos)))


s = conectar()
enviar(s, {"c": "modo", "v": "barrido"})
time.sleep(0.5)
enviar(s, {"c": "modulos", "v": "barrido.resumen"})
enviar(s, {"c": "barridoPuntos", "v": n})
enviar(s, {"c": "barridoRango", "desde": desde, "hasta": hasta})
pasadas, resumen, estado, bytes_esp = [], None, None, 0
fin = time.time() + segundos
s.settimeout(0.5)
while time.time() < fin:
    try:
        op, d = leer_trama(s)
    except socket.timeout:
        continue
    if op == 1:
        o = json.loads(d)
        if o.get("t") == "estado":
            estado = o
    elif d[0] == 2:
        nb = struct.unpack_from("<I", d, 4)[0]
        fc, fs = struct.unpack_from("<dd", d, 8)
        v = struct.unpack_from(f"<{nb}h", d, 32)
        pasadas.append((time.time(), nb, fc, fs, v))
        bytes_esp += len(d)
    elif d[0] == 5:
        li = struct.unpack_from("<H", d, 2)[0]
        lj = struct.unpack_from("<I", d, 4)[0]
        if d[8:8 + li] == b"barrido.resumen":
            resumen = json.loads(d[8 + li:8 + li + lj])
b = estado["barrido"] if estado else {}
print(f"estado: modo {estado and estado['modo']} · rango {b.get('desde')}–{b.get('hasta')} MHz · n {b.get('n')} (pedido {b.get('nPedido')}) · "
      f"funcionando {estado and estado['funcionando']} · error «{estado and estado['error']}» · LNA {estado and estado['lna']} VGA {estado and estado['vga']} amp {estado and estado['amp']} · pico ADC {estado and estado['frontal']['picoADC']}")
print("resumen:", resumen)
ult = [p for p in pasadas if abs(p[2] - (b.get('desde', 0) + b.get('hasta', 0)) * 0.5e6) < 1]
print(f"pasadas recibidas {len(pasadas)} ({len(ult)} del rango pedido) · {bytes_esp / max(1, segundos) / 1e3:.0f} KB/s de espectro")
if picos and ult:
    t, nb, fc, fs, _ = ult[-1]
    hz, f0 = fs / nb, fc - fs / 2
    # media en potencia de las pasadas del rango
    acum = [0.0] * nb
    for p in ult:
        for k, x in enumerate(p[4]):
            acum[k] += 10 ** (x / 1000)
    med = [10 * math.log10(a / len(ult)) for a in acum]
    orden = sorted(med)
    suelo = orden[nb // 2]
    print(f"suelo (mediana) {suelo:.1f} dBFS · bin {hz / 1e3:.2f} kHz · media de {len(ult)} pasadas")
    usados, lista = [False] * nb, []
    for k in sorted(range(nb), key=lambda k: -med[k]):
        if len(lista) >= picos or med[k] - suelo < 10:
            break
        if any(usados[max(0, k - 10):k + 11]):
            continue
        for j in range(max(0, k - 10), min(nb, k + 11)):
            usados[j] = True
        lista.append((f0 + k * hz, med[k], med[k] - suelo))
    for f, v, sobre in sorted(lista):
        print(f"  {f / 1e6:10.4f} MHz  {v:6.1f} dBFS  +{sobre:4.1f} dB")
s.close()
