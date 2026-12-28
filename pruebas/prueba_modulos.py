"""Prueba sin navegador de los modos y los módulos: pasa a AM, sintoniza, se suscribe a módulos, mide el audio
(tono de prueba con Goertzel) y vuelve a FM. Uso: python3 -I prueba_modulos.py PUERTO FRECUENCIA_AM [TONO_HZ]"""
import base64, json, math, os, socket, struct, sys, time

HOST = "127.0.0.1"
PUERTO = int(sys.argv[1]) if len(sys.argv) > 1 else 8019
F_AM = float(sys.argv[2]) if len(sys.argv) > 2 else 123e6
TONO = float(sys.argv[3]) if len(sys.argv) > 3 else 1000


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


def escuchar(s, segundos):
    """Cuenta mensajes por módulo, guarda el último resumen y el estado, y junta el audio (canal izquierdo)."""
    cuentas, resumen, estado, audio, fs_audio = {}, None, None, [], 48000
    fin = time.time() + segundos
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
            continue
        tipo = d[0]
        if tipo == 1:
            fs_audio = struct.unpack_from("<f", d, 4)[0]
            muestras = struct.unpack_from(f"<{(len(d) - 8) // 2}h", d, 8)
            audio.extend(muestras[0::2])
            clave = "audio"
        elif tipo == 5:
            largo_id, largo_json = struct.unpack_from("<HI", d, 2)
            clave = d[8:8 + largo_id].decode()
            j = json.loads(d[8 + largo_id:8 + largo_id + largo_json])
            if clave.endswith(".resumen"):
                resumen = j
        else:
            clave = {2: "espectro", 3: "emisora"}.get(tipo, str(tipo))
        cuentas[clave] = cuentas.get(clave, 0) + 1
    s.settimeout(None)
    return cuentas, resumen, estado, audio, fs_audio


def tono(audio, fs, f):
    """Potencia del tono f frente al resto (dB) y nivel total (dBFS), sobre el último segundo."""
    x = [v / 32767 for v in audio[-int(fs):]]
    if len(x) < 1000:
        return float("nan"), float("nan")
    w = 2 * math.cos(2 * math.pi * f / fs)
    s1 = s2 = 0.0
    for v in x:
        s0 = v + w * s1 - s2
        s2, s1 = s1, s0
    pt = (s1 * s1 + s2 * s2 - w * s1 * s2) * 2 / len(x) ** 2
    total = sum(v * v for v in x) / len(x)
    if total < 1e-12:
        return float("nan"), -200.0
    return 10 * math.log10(max(pt, 1e-20) / max(total - pt, 1e-20)), 10 * math.log10(total)


def parte(nombre, r):
    c, res, est, au, fsa = r
    t, n = tono(au, fsa, TONO)
    print(f"{nombre}: modo {est['modo'] if est else '?'} · f {est['frecuencia'] if est else '?'} · fc {est['fc'] if est else '?'}")
    print("   mensajes:", c)
    if res:
        print("   resumen:", {k: res[k] for k in res if k in (
            "nivelDB", "enganchado", "desvioHz", "ppm", "ppmReloj", "cnrDB", "indicePico", "usandoSincrono",
            "silenciado", "hayPortadora", "d1", "coef1", "coef2")})
    print(f"   audio: {len(au)} muestras a {fsa:.1f} Hz · tono {TONO:.0f} Hz frente al resto {t:.1f} dB · nivel {n:.1f} dBFS")
    if est:
        print("   carga A", est["frontal"]["cargaA"], "perdidas", est["frontal"]["perdidas"])


s = conectar()
enviar(s, {"c": "modulos", "v": "am.resumen,am.canal,am.portadora,am.audio,am.deriva"})
enviar(s, {"c": "audio", "v": True})
enviar(s, {"c": "modo", "v": "am"})
enviar(s, {"c": "sintonizar", "f": F_AM})
parte("AM, envolvente", escuchar(s, 6))
enviar(s, {"c": "amSincrono", "v": True})
parte("AM, síncrono", escuchar(s, 4))
enviar(s, {"c": "amSilenciador", "v": -10})
parte("AM, silenciador a −10 dBFS", escuchar(s, 3))
enviar(s, {"c": "amSilenciador", "v": None})
enviar(s, {"c": "amSincrono", "v": False})
enviar(s, {"c": "modulos", "v": "fm.resumen,fm.canal"})
enviar(s, {"c": "modo", "v": "fm"})
parte("FM (sólo resumen y canal)", escuchar(s, 4))
s.close()
