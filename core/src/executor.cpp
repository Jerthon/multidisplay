#include "md/core/executor.hpp"

#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace md {
namespace {

// O nome aparece em depuradores e perfis.
void nameThisThread(const std::string& name) {
#if defined(_WIN32)
    ::SetThreadDescription(::GetCurrentThread(), std::wstring(name.begin(), name.end()).c_str());
#elif defined(__APPLE__)
    pthread_setname_np(name.c_str());
#else
    // O núcleo do Linux limita o nome a 15 caracteres.
    pthread_setname_np(pthread_self(), name.substr(0, 15).c_str());
#endif
}

} // namespace

ThreadExecutor::ThreadExecutor(std::string name)
    : thread_([this, name = std::move(name)] { run(name); }) {}

ThreadExecutor::~ThreadExecutor() {
    stop();
}

void ThreadExecutor::stop() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable() && thread_.get_id() != std::this_thread::get_id()) thread_.join();
    // Quem espera pela resposta de uma tarefa que não vai mais rodar precisa saber já. Fora da
    // trava, porque o destrutor das capturas pode publicar tarefas.
    decltype(tasks_) tasks;
    decltype(timers_) timers;
    const std::lock_guard lock(mutex_);
    tasks.swap(tasks_);
    timers.swap(timers_);
    deadlines_.clear();
}

void ThreadExecutor::post(Task task) {
    {
        const std::lock_guard lock(mutex_);
        if (stopping_) return;
        tasks_.push_back(std::move(task));
    }
    wake_.notify_one();
}

Executor::TimerId ThreadExecutor::postAfter(Micros delay, Task task) {
    TimerId id = 0;
    {
        const std::lock_guard lock(mutex_);
        if (stopping_) return 0;
        id = nextId_++;
        const Micros deadline = clock().now() + std::max(delay, Micros{0});
        timers_.emplace(TimerKey{deadline, id}, std::move(task));
        deadlines_.emplace(id, deadline);
    }
    wake_.notify_one();
    return id;
}

void ThreadExecutor::cancel(TimerId id) {
    const std::lock_guard lock(mutex_);
    const auto found = deadlines_.find(id);
    if (found == deadlines_.end()) return;
    timers_.erase(TimerKey{found->second, id});
    deadlines_.erase(found);
}

bool ThreadExecutor::isCurrent() const {
    return thread_.get_id() == std::this_thread::get_id();
}

void ThreadExecutor::run(const std::string& name) {
    nameThisThread(name);
    std::unique_lock lock(mutex_);
    while (!stopping_) {
        Task task;
        if (!timers_.empty() && timers_.begin()->first.first <= clock().now()) {
            // Roda direto, sem passar pela fila: lá, cancel() já não o alcançaria.
            auto node = timers_.extract(timers_.begin());
            deadlines_.erase(node.key().second);
            task = std::move(node.mapped());
        } else if (!tasks_.empty()) {
            task = std::move(tasks_.front());
            tasks_.pop_front();
        }
        if (task) {
            lock.unlock();
            task();
            // Destrói as capturas fora da trava: o destrutor delas pode publicar tarefas.
            task = nullptr;
            lock.lock();
            continue;
        }
        if (timers_.empty()) {
            wake_.wait(lock);
        } else {
            const Micros wait = timers_.begin()->first.first - clock().now();
            if (wait > Micros{0}) wake_.wait_for(lock, wait);
        }
    }
}

Executor::TimerId ManualExecutor::postAfter(Micros delay, Task task) {
    const TimerId id = nextId_++;
    timers_.emplace(std::pair{clock_.now() + std::max(delay, Micros{0}), id}, std::move(task));
    return id;
}

void ManualExecutor::cancel(TimerId id) {
    std::erase_if(timers_, [id](const auto& entry) { return entry.first.second == id; });
}

void ManualExecutor::runReady() {
    while (!tasks_.empty()) {
        Task task = std::move(tasks_.front());
        tasks_.pop_front();
        task();
    }
}

void ManualExecutor::advance(Micros delta) {
    const Micros target = clock_.now() + delta;
    runReady();
    while (!timers_.empty() && timers_.begin()->first.first <= target) {
        auto node = timers_.extract(timers_.begin());
        clock_.advance(std::max(node.key().first - clock_.now(), Micros{0}));
        node.mapped()();
        runReady();
    }
    clock_.advance(target - clock_.now());
}

void ManualExecutor::stall(Micros delta) {
    clock_.advance(delta);
    // Os temporizadores vencidos passam na frente das tarefas, como na thread de verdade.
    while (!timers_.empty() && timers_.begin()->first.first <= clock_.now()) {
        auto node = timers_.extract(timers_.begin());
        node.mapped()();
    }
    runReady();
}

} // namespace md
