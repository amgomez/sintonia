// Anillo sin cerrojos para un productor y un consumidor (Anillo.swift), y un aviso para despertar al consumidor.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <vector>

namespace sintonia {

template <typename T>
class Anillo {
public:
    explicit Anillo(size_t capacidad) : cap_(capacidad), buf_(capacidad) {}
    long disponibles() const { return escrito_.load(std::memory_order_acquire) - leido_.load(std::memory_order_acquire); }
    /// Elementos descartados por falta de sitio (el consumidor no da abasto).
    long perdidos() const { return perdidos_.load(std::memory_order_relaxed); }

    /// Productor. Si no cabe entero, se descarta entero y cuenta como perdido.
    bool escribir(const T* p, size_t n) {
        long w = escrito_.load(std::memory_order_relaxed);
        long r = leido_.load(std::memory_order_acquire);
        if (static_cast<size_t>(w - r) + n > cap_) {
            perdidos_.fetch_add(static_cast<long>(n), std::memory_order_relaxed);
            return false;
        }
        size_t pos = static_cast<size_t>(w) % cap_;
        size_t primero = std::min(n, cap_ - pos);
        std::memcpy(buf_.data() + pos, p, primero * sizeof(T));
        if (primero < n) std::memcpy(buf_.data(), p + primero, (n - primero) * sizeof(T));
        escrito_.store(w + static_cast<long>(n), std::memory_order_release);
        return true;
    }
    /// Consumidor: lee hasta `n` elementos; devuelve cuántos.
    size_t leer(T* dst, size_t n) {
        long r = leido_.load(std::memory_order_relaxed);
        long w = escrito_.load(std::memory_order_acquire);
        size_t m = std::min(n, static_cast<size_t>(w - r));
        if (!m) return 0;
        size_t pos = static_cast<size_t>(r) % cap_;
        size_t primero = std::min(m, cap_ - pos);
        std::memcpy(dst, buf_.data() + pos, primero * sizeof(T));
        if (primero < m) std::memcpy(dst + primero, buf_.data(), (m - primero) * sizeof(T));
        leido_.store(r + static_cast<long>(m), std::memory_order_release);
        return m;
    }
    /// Consumidor: descarta lo pendiente.
    void vaciar() { leido_.store(escrito_.load(std::memory_order_acquire), std::memory_order_release); }

private:
    size_t cap_;
    std::vector<T> buf_;
    std::atomic<long> escrito_{0}, leido_{0}, perdidos_{0};
};

/// Semáforo binario sencillo: el productor avisa y el consumidor espera sin plazo.
class Aviso {
public:
    void avisar() {
        { std::lock_guard<std::mutex> g(m_); hay_ = true; }
        cv_.notify_one();
    }
    void esperar() {
        std::unique_lock<std::mutex> g(m_);
        cv_.wait(g, [this] { return hay_; });
        hay_ = false;
    }

private:
    std::mutex m_;
    std::condition_variable cv_;
    bool hay_ = false;
};

}  // namespace sintonia
