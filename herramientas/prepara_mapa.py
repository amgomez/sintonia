# Prepara web/mapa.js, los contornos del mapa dibujado del modo ADS-B, desde Natural Earth (dominio público,
# https://www.naturalearthdata.com; los GeoJSON de github.com/nvkelso/natural-earth-vector, carpeta geojson/):
#   python3 -I herramientas/prepara_mapa.py DIR_CON_LOS_GEOJSON web/mapa.js
# Ficheros: ne_10m_coastline, ne_10m_admin_0_boundary_lines_land, ne_10m_admin_1_states_provinces_lines (sólo España y
# Portugal), ne_10m_airports y ne_10m_populated_places_simple (más de 100 000 habitantes). Se recorta a la península y
# alrededores, se simplifica (Douglas-Peucker, 0,003°) y las coordenadas van en milésimas de grado.
import json, sys

ORIGEN, DESTINO = sys.argv[1], sys.argv[2]
LON0, LON1, LAT0, LAT1 = -14.0, 7.0, 32.0, 47.0
TOL = 0.003

def dentro(p):
    return LON0 <= p[0] <= LON1 and LAT0 <= p[1] <= LAT1

def dp(pts, tol):
    if len(pts) < 3:
        return pts
    a, b = pts[0], pts[-1]
    dx, dy = b[0] - a[0], b[1] - a[1]
    n2 = dx * dx + dy * dy
    peor, idx = -1.0, 0
    for i in range(1, len(pts) - 1):
        p = pts[i]
        if n2 == 0:
            d = ((p[0] - a[0]) ** 2 + (p[1] - a[1]) ** 2) ** 0.5
        else:
            d = abs(dy * p[0] - dx * p[1] + b[0] * a[1] - b[1] * a[0]) / n2 ** 0.5
        if d > peor:
            peor, idx = d, i
    if peor <= tol:
        return [a, b]
    return dp(pts[:idx + 1], tol)[:-1] + dp(pts[idx:], tol)

def lineas(nombre, filtro=None):
    j = json.load(open(f"{ORIGEN}/{nombre}.geojson"))
    salida = []
    for f in j["features"]:
        if filtro and not filtro(f["properties"]):
            continue
        g = f["geometry"]
        partes = g["coordinates"] if g["type"] == "MultiLineString" else [g["coordinates"]]
        for parte in partes:
            tramo = []
            for p in parte:
                if dentro(p):
                    tramo.append(p)
                else:
                    if len(tramo) > 1:
                        salida.append(tramo)
                    tramo = []
            if len(tramo) > 1:
                salida.append(tramo)
    r = []
    for t in salida:
        s = dp(t, TOL)
        if len(s) > 1:
            r.append([v for p in s for v in (round(p[0] * 1000), round(p[1] * 1000))])
    return r

costa = lineas("ne_10m_coastline")
fronteras = lineas("ne_10m_admin_0_boundary_lines_land")
provincias = lineas("ne_10m_admin_1_states_provinces_lines", lambda p: p.get("ADM0_A3") in ("ESP", "PRT"))

aeropuertos = []
for f in json.load(open(f"{ORIGEN}/ne_10m_airports.geojson"))["features"]:
    p, c = f["properties"], f["geometry"]["coordinates"]
    if dentro(c):
        codigo = p.get("gps_code") or p.get("iata_code") or ""
        aeropuertos.append([round(c[0] * 1000), round(c[1] * 1000), codigo, p.get("name_es") or p.get("name") or ""])

ciudades = []
for f in json.load(open(f"{ORIGEN}/ne_10m_populated_places_simple.geojson"))["features"]:
    p, c = f["properties"], f["geometry"]["coordinates"]
    if dentro(c) and (p.get("pop_max") or 0) >= 100000:
        ciudades.append([round(c[0] * 1000), round(c[1] * 1000), p["name"], p["pop_max"]])
ciudades.sort(key=lambda x: -x[3])

with open(DESTINO, "w") as s:
    s.write("'use strict';\n")
    s.write("// Contornos del mapa dibujado del modo ADS-B: Natural Earth (dominio público, naturalearthdata.com), recortados a\n")
    s.write("// la península y alrededores y simplificados. Coordenadas en milésimas de grado: [lon, lat, lon, lat, …].\n")
    s.write("// Lo genera herramientas/prepara_mapa.py; no se edita a mano.\n")
    s.write("const MAPA = ")
    json.dump({"costa": costa, "fronteras": fronteras, "provincias": provincias, "aeropuertos": aeropuertos,
               "ciudades": ciudades}, s, ensure_ascii=False, separators=(",", ":"))
    s.write(";\n")
n = lambda l: sum(len(x) // 2 for x in l)
print(f"costa {len(costa)} tramos ({n(costa)} puntos), fronteras {len(fronteras)} ({n(fronteras)}), provincias "
      f"{len(provincias)} ({n(provincias)}), aeropuertos {len(aeropuertos)}, ciudades {len(ciudades)}")
