// Execução serializada de tarefas e temporizadores. Todo o estado de sessão vive em um executor,
// o que dispensa travas na lógica de negócio.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "md/core/clock.hpp"

namespace md {

// Fila de tarefas com relógio próprio: com thread em produção, manual nos testes.
class Executor {
  public:
    using Task = std::function<void()>;
    using TimerId = std::uint64_t;

    Executor() = default;
    Executor(const Executor&) = delete;
    Executor& operator=(const Executor&) = delete;
    virtual ~Executor() = default;

    // Enfileira para rodar assim que possível, na ordem de chegada.
    virtual void post(Task task) = 0;
    // Agenda para depois de `delay`. O identificador serve para cancelar.
    virtual TimerId postAfter(Micros delay, Task task) = 0;
    // Cancela um temporizador pendente. Ignora identificadores já executados.
    virtual void cancel(TimerId id) = 0;
    [[nodiscard]] virtual bool isCurrent() const = 0;
    [[nodiscard]] virtual const Clock& clock() const = 0;
};

// Executor com thread própria, usado em produção.
class ThreadExecutor final : public Executor {
  public:
    explicit ThreadExecutor(std::string name);
    ~ThreadExecutor() override;

    void post(Task task) override;
    TimerId postAfter(Micros delay, Task task) override;
    void cancel(TimerId id) override;
    [[nodiscard]] bool isCurrent() const override;
    [[nodiscard]] const Clock& clock() const override { return SteadyClock::instance(); }

    // Encerra a thread e descarta o que estava pendente. Pode ser chamado mais de uma vez.
    void stop();

  private:
    using TimerKey = std::pair<Micros, TimerId>;

    void run(const std::string& name);

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Task> tasks_;
    std::map<TimerKey, Task> timers_;
    std::map<TimerId, Micros> deadlines_;
    TimerId nextId_ = 1;
    bool stopping_ = false;
    std::thread thread_;
};

// Executor determinístico para testes: nada roda até o teste avançar o tempo.
class ManualExecutor final : public Executor {
  public:
    void post(Task task) override { tasks_.push_back(std::move(task)); }
    TimerId postAfter(Micros delay, Task task) override;
    void cancel(TimerId id) override;
    [[nodiscard]] bool isCurrent() const override { return true; }
    [[nodiscard]] const Clock& clock() const override { return clock_; }

    // Executa tudo o que já está pronto, inclusive tarefas criadas durante a execução.
    void runReady();
    // Avança o tempo disparando cada temporizador no instante exato em que vence.
    void advance(Micros delta);
    // Imita uma máquina que travou: o tempo passa sem nada rodar, e o que venceu roda atrasado.
    void stall(Micros delta);

  private:
    ManualClock clock_;
    std::deque<Task> tasks_;
    std::map<std::pair<Micros, TimerId>, Task> timers_;
    TimerId nextId_ = 1;
};

} // namespace md
