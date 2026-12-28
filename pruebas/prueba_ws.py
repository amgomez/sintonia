"""Cliente WebSocket mínimo para probar el servidor de Sintonía sin navegador."""
import base64, json, os, socket, struct, sys, time

HOST, PUERTO = "127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 8019

def conectar():
    s = socket.create_connection((HOST, PUERTO))
    clave = base64.b64encode(os.urandom(16)).decode()
    s.sendall((f"GET /ws HTTP/1.1\r\nHost: {HOST}:{PUERTO}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               f"Sec-WebSocket-Key: {clave}\r\nSec-WebSocket-Version: 13\r\nOrigin: http://{HOST}:{PUERTO}\r\n\r\n").encode())
    cab = b""
    while b"\r\n\r\n" not in cab:
        cab += s.recv(1)
    linea = cab.split(b"\r\n")[0].decode()
    assert "101" in linea, linea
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
    cab = bytes([0x81, 0x80 | len(datos)]) if len(datos) < 126 else bytes([0x81, 0x80 | 126]) + struct.pack(">H", len(datos))
    s.sendall(cab + m + bytes(b ^ m[i % 4] for i, b in enumerate(datos)))

def escuchar(s, segundos):
    cuentas, bytes_tipo, ultimo_estado = {}, {}, None
    fin = time.time() + segundos
    s.settimeout(0.5)
    while time.time() < fin:
        try:
            op, d = leer_trama(s)
        except socket.timeout:
            continue
        if op == 1:
            o = json.loads(d)
            clave = o.get("t")
            if clave == "estado":
                ultimo_estado = o
        else:
            clave = {1: "audio", 2: "espectro"}.get(d[0]) or (d[8:8 + struct.unpack_from("<H", d, 2)[0]].decode() if d[0] == 5 else d[0])
        cuentas[clave] = cuentas.get(clave, 0) + 1
        bytes_tipo[clave] = bytes_tipo.get(clave, 0) + len(d)
    s.settimeout(None)
    return cuentas, bytes_tipo, ultimo_estado

s = conectar()
t0 = time.time()
op, d = leer_trama(s)
e = json.loads(d)
print("primer mensaje:", e["t"], "funcionando" if e["funcionando"] else "parado", "·", e["fuente"], "·", e["error"] or "sin error")
c, b, e = escuchar(s, 6)
print("6 s:", {k: f"{v} msj, {b[k] / 6 / 1024:.0f} KB/s" for k, v in c.items()})
print("estado:", e["fuente"], "fs", e["fs"], "fc", e["fc"], "f", e["frecuencia"], "emisoras", len(e["emisoras"]),
      "con RDS", sum(1 for x in e["emisoras"] if x["rds"]), "cargas A/B", e["frontal"]["cargaA"], e["frontal"]["cargaB"],
      "USB", e["frontal"]["usb"], "VGA", e["vga"], "pico ADC", e["frontal"]["picoADC"])
enviar(s, {"c": "modulos", "v": "fm.resumen"})
enviar(s, {"c": "modo", "v": "fm"})
enviar(s, {"c": "audio", "v": True})
enviar(s, {"c": "sintonizar", "f": 99500000})
c, b, e = escuchar(s, 5)
print("5 s con audio:", {k: f"{v} msj, {b[k] / 5 / 1024:.0f} KB/s" for k, v in c.items()})
print("estado:", "f", e["frecuencia"], "fc", e["fc"], [(x["f"] / 1e6, x["nombre"]) for x in e["emisoras"] if x["nombre"]][:30])
s.close()

# desglose por módulo (bytes por mensaje), con todos los de la FM a la vista
if len(sys.argv) > 2:
    s = conectar()
    enviar(s, {"c": "modulos", "v": "fm.resumen,fm.canal,fm.mpx,fm.piloto,fm.relojes,fm.costas,fm.gardner,fm.bloques"})
    tam, n = {}, {}
    fin = time.time() + 4
    while time.time() < fin:
        op, d = leer_trama(s)
        if op != 2 or d[0] != 5:
            continue
        mod = d[8:8 + struct.unpack_from("<H", d, 2)[0]].decode()
        tam[mod] = tam.get(mod, 0) + len(d)
        n[mod] = n.get(mod, 0) + 1
    print("media por mensaje (bytes):", {k: tam[k] // n[k] for k in tam})
    s.close()
