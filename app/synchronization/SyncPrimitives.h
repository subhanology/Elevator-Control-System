#pragma once

#include <cstddef>
#include <cstdint>
#include <pthread.h>
#include <semaphore.h>

namespace elevator::sync {

class PosixMutex {
public:
    PosixMutex();
    ~PosixMutex();

    PosixMutex(const PosixMutex&) = delete;
    PosixMutex& operator=(const PosixMutex&) = delete;

    int lock() noexcept;
    int tryLock() noexcept;
    int unlock() noexcept;
    pthread_mutex_t* nativeHandle() noexcept { return &mutex_; }

private:
    pthread_mutex_t mutex_{};
};

class PosixLockGuard {
public:
    explicit PosixLockGuard(PosixMutex& mutex) noexcept;
    ~PosixLockGuard();

    PosixLockGuard(const PosixLockGuard&) = delete;
    PosixLockGuard& operator=(const PosixLockGuard&) = delete;

    bool ownsLock() const noexcept { return locked_; }

private:
    PosixMutex& mutex_;
    bool locked_;
};

class PosixSemaphore {
public:
    explicit PosixSemaphore(unsigned int initialValue = 0);
    ~PosixSemaphore();

    PosixSemaphore(const PosixSemaphore&) = delete;
    PosixSemaphore& operator=(const PosixSemaphore&) = delete;

    bool post() noexcept;
    bool wait() noexcept;
    bool tryWait() noexcept;
    bool timedWait(uint64_t timeoutMs) noexcept;
    int value() noexcept;

private:
    sem_t sem_{};
    bool initialized_;
};

class ReadWriteLock {
public:
    ReadWriteLock();
    ~ReadWriteLock();

    ReadWriteLock(const ReadWriteLock&) = delete;
    ReadWriteLock& operator=(const ReadWriteLock&) = delete;

    void lockRead() noexcept;
    void lockWrite() noexcept;
    void unlock() noexcept;

private:
    pthread_rwlock_t rwlock_{};
};

class ReadLockGuard {
public:
    explicit ReadLockGuard(ReadWriteLock& lock) noexcept : lock_(lock) { lock_.lockRead(); }
    ~ReadLockGuard() { lock_.unlock(); }

    ReadLockGuard(const ReadLockGuard&) = delete;
    ReadLockGuard& operator=(const ReadLockGuard&) = delete;

private:
    ReadWriteLock& lock_;
};

class WriteLockGuard {
public:
    explicit WriteLockGuard(ReadWriteLock& lock) noexcept : lock_(lock) { lock_.lockWrite(); }
    ~WriteLockGuard() { lock_.unlock(); }

    WriteLockGuard(const WriteLockGuard&) = delete;
    WriteLockGuard& operator=(const WriteLockGuard&) = delete;

private:
    ReadWriteLock& lock_;
};

class ThreadBarrier {
public:
    explicit ThreadBarrier(std::size_t participantCount);
    ~ThreadBarrier();

    ThreadBarrier(const ThreadBarrier&) = delete;
    ThreadBarrier& operator=(const ThreadBarrier&) = delete;

    void arriveAndWait();

private:
    pthread_mutex_t mutex_{};
    pthread_cond_t cond_{};
    std::size_t threshold_;
    std::size_t count_;
    std::size_t generation_;
};

}  // namespace elevator::sync
