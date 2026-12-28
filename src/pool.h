// Reparto de trabajo en paralelo (el concurrentPerform de la app de Mac): unos hilos fijos que
// duermen en una variable de condición entre llamada y llamada, sin girar en vacío.
// Las tareas son gruesas (ramas del banco, monitores), así que cada una se reclama con el cerrojo:
// un hilo rezagado de una llamada anterior no puede quedarse con tareas de la siguiente.
#pragma once
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace sintonia {

class Reparto {
public:
    explicit Reparto(int hilos) {
        for (int k = 0; k < hilos; k++) hilos_.emplace_back([this] { trabajar(); });
    }
    ~Reparto() {
        {
            std::lock_guard<std::mutex> g(m_);
            fin_ = true;
            generacion_++;
        }
        cv_.notify_all();
        for (auto& h : hilos_) h.join();
    }
    Reparto(const Reparto&) = delete;
    Reparto& operator=(const Reparto&) = delete;

    int hilos() const { return static_cast<int>(hilos_.size()); }

    /// Ejecuta f(0..n−1) repartido entre los hilos y el que llama; vuelve cuando han acabado todas.
    void paraCada(int n, const std::function<void(int)>& f) {
        if (n <= 0) return;
        if (n == 1 || hilos_.empty()) { for (int i = 0; i < n; i++) f(i); return; }
        unsigned long gen;
        {
            std::lock_guard<std::mutex> g(m_);
            tarea_ = &f;
            total_ = n;
            siguiente_ = 0;
            pendientes_ = n;
            gen = ++generacion_;
        }
        cv_.notify_all();
        consumir(gen);
        std::unique_lock<std::mutex> g(m_);
        hecho_.wait(g, [this] { return pendientes_ == 0; });
        tarea_ = nullptr;
    }

private:
    void consumir(unsigned long gen) {
        for (;;) {
            int i;
            const std::function<void(int)>* f;
            {
                std::lock_guard<std::mutex> g(m_);
                if (gen != generacion_ || !tarea_ || siguiente_ >= total_) return;
                i = siguiente_++;
                f = tarea_;
            }
            (*f)(i);
            std::lock_guard<std::mutex> g(m_);
            if (--pendientes_ == 0) hecho_.notify_all();
        }
    }
    void trabajar() {
        unsigned long vista = 0;
        for (;;) {
            unsigned long gen;
            {
                std::unique_lock<std::mutex> g(m_);
                cv_.wait(g, [&] { return generacion_ != vista; });
                vista = gen = generacion_;
                if (fin_) return;
            }
            consumir(gen);
        }
    }

    std::vector<std::thread> hilos_;
    std::mutex m_;
    std::condition_variable cv_, hecho_;
    const std::function<void(int)>* tarea_ = nullptr;
    int total_ = 0, siguiente_ = 0, pendientes_ = 0;
    unsigned long generacion_ = 0;
    bool fin_ = false;
};

}  // namespace sintonia
