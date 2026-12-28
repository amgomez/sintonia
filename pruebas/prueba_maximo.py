"""Por qué el máximo retenido del barrido se queda alto: lo calcula como el navegador (máximo de los máximos de cada
envío y media exponencial de 10 envíos en potencia) en dos tandas: control, con la ganancia automática quieta, y con
una subida forzada de ganancia (LNA 32, VGA 30) de 3 s antes de volver al automático. Como el navegador, pone las
trazas a cero cuando cambia la ganancia. Da, por zonas, la mediana de (máximo − media) en dB y las ganancias por las que
pasó. El 14/12/2026, sin el arreglo (ni tirar pasadas en el servidor ni poner a cero): control 0,8–1,1 dB; con la subida,
13–25 dB, que se quedaban.

python3 -I pruebas/prueba_maximo.py PUERTO
"""
import base64, json, math, os, socket, struct, sys, time

puerto = int(sys.argv[1])
HOST = "127.0.0.1"


def conectar():
    s = socket.create_connection((HOST, puerto))
    clave = base64.b64encode(os.urandom(16)).decode()
    s.sendall((f"GET /ws HTTP/1.1\r\nHost: {HOST}:{puerto}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               f"Sec-WebSocket-Key: {clave}\r\nSec-WebSocket-Version: 13\r\nOrigin: http://{HOST}:{puerto}\r\n\r\n").encode())
    cab = b""
    while b"\r\n\r\n" not in cab:
        cab += s.recv(1)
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
    s.sendall(bytes([0x81, 0x80 | len(d)]) + m + bytes(x ^ m[i % 4] for i, x in enumerate(d)))


def tanda(s, segundos, al_empezar=None):
    mx = med = None
    cuenta, ganancias, f0, hz = 0, [], 0, 1
    fin = time.time() + segundos
    t0 = time.time()
    hecho = False
    s.settimeout(0.5)
    while time.time() < fin:
        if al_empezar and not hecho:
            al_empezar(s, t0)
        try:
            op, d = trama(s)
        except socket.timeout:
            continue
        if op == 1:
            o = json.loads(d)
            if o.get("t") == "estado" and o["modo"] == "barrido":
                g = (o["lna"], o["vga"], o["amp"])
                if not ganancias or ganancias[-1][1] != g:
                    if ganancias and mx is not None:   # como el navegador: con otra ganancia, las trazas de cero
                        mx, med, cuenta = [-400.0] * len(mx), [0.0] * len(mx), 0
                    ganancias.append((round(time.time() - t0, 1), g))
        elif d[0] == 2:
            nb = struct.unpack_from("<I", d, 4)[0]
            fc, fs = struct.unpack_from("<dd", d, 8)
            cr = struct.unpack_from(f"<{nb}h", d, 32)
            su = struct.unpack_from(f"<{nb}h", d, 32 + 2 * nb)
            f0, hz = fc - fs / 2, fs / nb
            if mx is None or len(mx) != nb:
                mx, med, cuenta = [-400.0] * nb, [0.0] * nb, 0
            a = 1 / min(cuenta + 1, 10)
            for k in range(nb):
                mx[k] = max(mx[k], su[k] / 100)
                med[k] += a * (10 ** (cr[k] / 1000) - med[k])
            cuenta += 1
    def zona(a, b):
        ks = [k for k in range(len(mx)) if a * 1e6 <= f0 + k * hz < b * 1e6]
        dif = sorted(mx[k] - 10 * math.log10(med[k] + 1e-30) for k in ks)
        return dif[len(dif) // 2]
    return cuenta, ganancias, {z: round(zona(*z), 1) for z in [(20, 60), (140, 160), (300, 400), (500, 600)]}


s = conectar()
enviar(s, {"c": "modo", "v": "barrido"})
time.sleep(1)
enviar(s, {"c": "modulos", "v": "barrido.resumen"})
enviar(s, {"c": "auto", "v": True})
enviar(s, {"c": "barridoRango", "desde": 1, "hasta": 601})
tanda(s, 6)  # que arranque y se asiente la ganancia
print("control (ganancia automática quieta, 15 s):", tanda(s, 15))
estado_forzado = {"fase": 0}


def forzar(s, t0):
    t = time.time() - t0
    if estado_forzado["fase"] == 0:
        enviar(s, {"c": "ganancias", "lna": 32, "vga": 30, "amp": False})
        estado_forzado["fase"] = 1
    elif estado_forzado["fase"] == 1 and t > 3:
        enviar(s, {"c": "auto", "v": True})
        estado_forzado["fase"] = 2


print("con 3 s de ganancia alta y vuelta al automático (18 s):", tanda(s, 18, forzar))
s.close()
