#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "threads/ManagedPthread.h"

#include <climits>
#include <unistd.h>

namespace elevator::threads {

ManagedPthread::ManagedPthread(std::string name, std::size_t requestedStackSizeBytes)
    : name_(std::move(name)),
      requestedStackSizeBytes_(requestedStackSizeBytes),
      configuredStackSizeBytes_(normalizeStackSize(requestedStackSizeBytes)),
      observedActualStackSizeBytes_(0),
      running_(false),
      joinable_(false) {}

ManagedPthread::~ManagedPthread() {
    if (joinable_) {
        join();
    }
}

std::size_t ManagedPthread::normalizeStackSize(std::size_t requestedBytes) noexcept {
    const long minStackRaw = PTHREAD_STACK_MIN;
    const std::size_t minStack =
        (minStackRaw > 0) ? static_cast<std::size_t>(minStackRaw) : 16384U;
    std::size_t target = (requestedBytes > minStack) ? requestedBytes : minStack;

    const long pageRaw = ::sysconf(_SC_PAGESIZE);
    const std::size_t pageSize =
        (pageRaw > 0) ? static_cast<std::size_t>(pageRaw) : 4096U;
    const std::size_t rem = target % pageSize;
    if (rem != 0) {
        target += (pageSize - rem);
    }
    return target;
}

bool ManagedPthread::start(std::function<void()> task) {
    if (joinable_ || !task) {
        return false;
    }

    task_ = std::move(task);
    observedActualStackSizeBytes_.store(0);

    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0) {
        return false;
    }

    if (pthread_attr_setstacksize(&attr, configuredStackSizeBytes_) != 0) {
        pthread_attr_destroy(&attr);
        return false;
    }

    std::size_t readBackSize = 0;
    if (pthread_attr_getstacksize(&attr, &readBackSize) == 0 && readBackSize > 0) {
        configuredStackSizeBytes_ = readBackSize;
    }

    running_.store(true);
    const int rc = pthread_create(&handle_, &attr, &ManagedPthread::threadEntry, this);
    pthread_attr_destroy(&attr);

    if (rc != 0) {
        running_.store(false);
        return false;
    }

    joinable_ = true;
    return true;
}

bool ManagedPthread::join() {
    if (!joinable_) {
        return false;
    }
    const int rc = pthread_join(handle_, nullptr);
    joinable_ = false;
    running_.store(false);
    return rc == 0;
}

void* ManagedPthread::threadEntry(void* arg) {
    auto* self = static_cast<ManagedPthread*>(arg);

    pthread_attr_t liveAttr;
    if (pthread_getattr_np(pthread_self(), &liveAttr) == 0) {
        std::size_t actualSize = 0;
        if (pthread_attr_getstacksize(&liveAttr, &actualSize) == 0) {
            self->observedActualStackSizeBytes_.store(actualSize);
        }
        pthread_attr_destroy(&liveAttr);
    }

    if (self->task_) {
        self->task_();
    }

    self->running_.store(false);
    return nullptr;
}

}  // namespace elevator::threads
