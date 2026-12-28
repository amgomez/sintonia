// JSON mínimo: un escritor para las instantáneas y un lector de objetos planos para las órdenes del navegador.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace sintonia {

class EscritorJSON {
public:
    std::string s;
    EscritorJSON& abrirObjeto() { coma(); s += '{'; primero_ = true; return *this; }
    EscritorJSON& cerrarObjeto() { s += '}'; primero_ = false; return *this; }
    EscritorJSON& abrirLista() { coma(); s += '['; primero_ = true; return *this; }
    EscritorJSON& cerrarLista() { s += ']'; primero_ = false; return *this; }
    EscritorJSON& clave(const char* k) { coma(); cadena(k); s += ':'; primero_ = true; return *this; }
    EscritorJSON& numero(double v, int dec = 3) {
        coma();
        if (!std::isfinite(v)) { s += "null"; return *this; }
        char b[48];
        if (dec <= 0 && std::fabs(v) < 9e15) std::snprintf(b, sizeof b, "%.0f", v);
        else std::snprintf(b, sizeof b, "%.*f", dec, v);
        s += b;
        return *this;
    }
    EscritorJSON& entero(long v) { coma(); s += std::to_string(v); return *this; }
    EscritorJSON& booleano(bool v) { coma(); s += v ? "true" : "false"; return *this; }
    EscritorJSON& nulo() { coma(); s += "null"; return *this; }
    EscritorJSON& texto(const std::string& v) { coma(); cadena(v.c_str()); return *this; }
    /// Un valor ya escrito en JSON (un objeto entero, por ejemplo).
    EscritorJSON& crudo(const std::string& v) { coma(); s += v; return *this; }
    // atajos clave-valor
    EscritorJSON& n(const char* k, double v, int dec = 3) { return clave(k).numero(v, dec); }
    EscritorJSON& i(const char* k, long v) { return clave(k).entero(v); }
    EscritorJSON& b(const char* k, bool v) { return clave(k).booleano(v); }
    EscritorJSON& t(const char* k, const std::string& v) { return clave(k).texto(v); }

private:
    void coma() {
        if (!primero_ && !s.empty()) {
            char u = s.back();
            if (u != '{' && u != '[' && u != ':') s += ',';
        }
        primero_ = false;
    }
    void cadena(const char* p) {
        s += '"';
        for (; *p; p++) {
            unsigned char c = static_cast<unsigned char>(*p);
            if (c == '"') s += "\\\"";
            else if (c == '\\') s += "\\\\";
            else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); s += b; }
            else s += static_cast<char>(c);
        }
        s += '"';
    }
    bool primero_ = true;
};

/// Valor de una orden: número, booleano, nulo o texto.
struct ValorJSON {
    enum Tipo { NADA, NUMERO, BOOLEANO, NULO, TEXTO } tipo = NADA;
    double num = 0;
    bool b = false;
    std::string txt;
};

/// Lee un objeto plano {"clave": valor, …} (sin anidar). Devuelve false si no es válido.
inline bool leerObjetoJSON(const std::string& s, std::map<std::string, ValorJSON>& out) {
    size_t i = 0;
    auto blanco = [&] { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++; };
    auto cadena = [&](std::string& r) -> bool {
        if (i >= s.size() || s[i] != '"') return false;
        i++;
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c == '\\' && i < s.size()) {
                char e = s[i++];
                if (e == 'n') r += '\n';
                else if (e == 't') r += '\t';
                else if (e == 'u' && i + 4 <= s.size()) {
                    unsigned v = std::stoul(s.substr(i, 4), nullptr, 16);
                    i += 4;
                    if (v < 0x80) r += static_cast<char>(v);
                    else if (v < 0x800) { r += static_cast<char>(0xC0 | (v >> 6)); r += static_cast<char>(0x80 | (v & 0x3F)); }
                    else { r += static_cast<char>(0xE0 | (v >> 12)); r += static_cast<char>(0x80 | ((v >> 6) & 0x3F)); r += static_cast<char>(0x80 | (v & 0x3F)); }
                } else r += e;
            } else r += c;
        }
        if (i >= s.size()) return false;
        i++;
        return true;
    };
    try {
        blanco();
        if (i >= s.size() || s[i] != '{') return false;
        i++;
        blanco();
        if (i < s.size() && s[i] == '}') return true;
        for (;;) {
            blanco();
            std::string k;
            if (!cadena(k)) return false;
            blanco();
            if (i >= s.size() || s[i] != ':') return false;
            i++;
            blanco();
            ValorJSON v;
            if (i >= s.size()) return false;
            if (s[i] == '"') { v.tipo = ValorJSON::TEXTO; if (!cadena(v.txt)) return false; }
            else if (s.compare(i, 4, "true") == 0) { v.tipo = ValorJSON::BOOLEANO; v.b = true; i += 4; }
            else if (s.compare(i, 5, "false") == 0) { v.tipo = ValorJSON::BOOLEANO; v.b = false; i += 5; }
            else if (s.compare(i, 4, "null") == 0) { v.tipo = ValorJSON::NULO; i += 4; }
            else {
                size_t fin = i;
                while (fin < s.size() && std::string("+-0123456789.eE").find(s[fin]) != std::string::npos) fin++;
                if (fin == i) return false;
                v.tipo = ValorJSON::NUMERO;
                v.num = std::stod(s.substr(i, fin - i));
                i = fin;
            }
            out[k] = v;
            blanco();
            if (i < s.size() && s[i] == ',') { i++; continue; }
            if (i < s.size() && s[i] == '}') return true;
            return false;
        }
    } catch (...) {
        return false;
    }
}

/// Mensaje binario: campos alineados para leerlos con DataView y vistas tipadas en el navegador.
class EscritorBinario {
public:
    std::string b;
    void u8(uint8_t v) { b.push_back(static_cast<char>(v)); }
    void u16(uint16_t v) { b.append(reinterpret_cast<const char*>(&v), 2); }
    void u32(uint32_t v) { b.append(reinterpret_cast<const char*>(&v), 4); }
    void f32(float v) { b.append(reinterpret_cast<const char*>(&v), 4); }
    void f64(double v) { b.append(reinterpret_cast<const char*>(&v), 8); }
    void bytes(const void* p, size_t n) { b.append(static_cast<const char*>(p), n); }
    void alinear(size_t a = 4) { while (b.size() % a) b.push_back(0); }
};

}  // namespace sintonia
