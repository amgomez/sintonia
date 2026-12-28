// Descubrimiento de emisoras a partir de la potencia de los canales del banco polifásico (Descubrimiento.swift).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace sintonia {

struct Candidata {
    int indice;        // índice del canal en el banco (0..M−1)
    int k;             // canal con signo (−M/2..M/2)
    double nivelDB;
    double sobreSuelo;
};

/// Máximos locales que superan el suelo (percentil 25) en `margenDB`, fuera de los bordes del banco.
inline std::vector<Candidata> descubrirEmisoras(const std::vector<double>& potencias, long ventanas, double& sueloDB,
                                                double margenDB = 8, int bordes = 3, int maxK = -1) {
    std::vector<Candidata> lista;
    int m = static_cast<int>(potencias.size());
    sueloDB = -200;
    if (ventanas <= 0 || m <= 4) return lista;
    std::vector<double> db(m);
    for (int c = 0; c < m; c++) db[c] = 10 * std::log10(std::max(potencias[c] / static_cast<double>(ventanas), 1e-20));
    std::vector<double> ordenado = db;
    std::sort(ordenado.begin(), ordenado.end());
    double suelo = ordenado[m / 4];   // percentil 25: en una banda llena, la mediana cae sobre emisoras
    sueloDB = suelo;
    int limite = maxK >= 0 ? maxK : (m / 2 - bordes);
    for (int c = 0; c < m; c++) {
        int k = c <= m / 2 ? c : c - m;
        if (std::abs(k) > limite) continue;
        double izq = db[(c - 1 + m) % m], der = db[(c + 1) % m];
        if (db[c] >= izq && db[c] >= der && db[c] - suelo >= margenDB)
            lista.push_back({c, k, db[c], db[c] - suelo});
    }
    std::sort(lista.begin(), lista.end(), [](const Candidata& a, const Candidata& b) { return a.k < b.k; });
    return lista;
}

}  // namespace sintonia
