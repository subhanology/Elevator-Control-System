#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <pthread.h>
#include <string>

namespace elevator::threads {

class ManagedPthread {
public:
    ManagedPthread(std::string name, std::size_t requestedStackSizeBytes);
    ~ManagedPthread();

    ManagedPthread(const ManagedPthread&) = delete;
    ManagedPthread& operator=(const ManagedPthread&) = delete;

    bool start(std::function<void()> task);
    bool join();

    bool isRunning() const noexcept { return running_.load(); }
    const std::string& name() const noexcept { return name_; }
    std::size_t configuredStackSizeBytes() const noexcept { return configuredStackSizeBytes_; }
    std::size_t observedActualStackSizeBytes() const noexcept {
        return observedActualStackSizeBytes_.load();
    }

    static std::size_t normalizeStackSize(std::size_t requestedBytes) noexcept;

private:
    static void* threadEntry(void* arg);

    std::string name_;
    std::size_t requestedStackSizeBytes_;
    std::size_t configuredStackSizeBytes_;
    std::atomic<std::size_t> observedActualStackSizeBytes_;
    std::atomic<bool> running_;
    bool joinable_;
    pthread_t handle_{};
    std::function<void()> task_;
};

}  // namespace elevator::threads
