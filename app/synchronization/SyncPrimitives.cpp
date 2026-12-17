#include "synchronization/SyncPrimitives.h"

#include <cerrno>
#include <ctime>

namespace elevator::sync
{

    PosixMutex::PosixMutex()
    {
        pthread_mutexattr_t attr;
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK);
        pthread_mutex_init(&mutex_, &attr);
        pthread_mutexattr_destroy(&attr);
    }

    PosixMutex::~PosixMutex()
    {
        pthread_mutex_destroy(&mutex_);
    }

    int PosixMutex::lock() noexcept
    {
        return pthread_mutex_lock(&mutex_);
    }

    int PosixMutex::tryLock() noexcept
    {
        return pthread_mutex_trylock(&mutex_);
    }

    int PosixMutex::unlock() noexcept
    {
        return pthread_mutex_unlock(&mutex_);
    }

    PosixLockGuard::PosixLockGuard(PosixMutex &mutex) noexcept
        : mutex_(mutex), locked_(mutex.lock() == 0) {}

    PosixLockGuard::~PosixLockGuard()
    {
        if (locked_)
        {
            mutex_.unlock();
        }
    }

    PosixSemaphore::PosixSemaphore(unsigned int initialValue)
        : initialized_(sem_init(&sem_, 0, initialValue) == 0) {}

    PosixSemaphore::~PosixSemaphore()
    {
        if (initialized_)
        {
            sem_destroy(&sem_);
        }
    }

    bool PosixSemaphore::post() noexcept
    {
        return initialized_ && (sem_post(&sem_) == 0);
    }

    bool PosixSemaphore::wait() noexcept
    {
        if (!initialized_)
        {
            return false;
        }
        while (sem_wait(&sem_) != 0)
        {
            if (errno != EINTR)
            {
                return false;
            }
        }
        return true;
    }

    bool PosixSemaphore::tryWait() noexcept
    {
        if (!initialized_)
        {
            return false;
        }
        while (sem_trywait(&sem_) != 0)
        {
            if (errno != EINTR)
            {
                return false;
            }
        }
        return true;
    }

    bool PosixSemaphore::timedWait(uint64_t timeoutMs) noexcept
    {
        if (!initialized_)
        {
            return false;
        }
        struct timespec ts{};
        if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
        {
            return false;
        }
        ts.tv_sec += static_cast<time_t>(timeoutMs / 1000ULL);
        ts.tv_nsec += static_cast<long>((timeoutMs % 1000ULL) * 1000000ULL);
        if (ts.tv_nsec >= 1000000000L)
        {
            ts.tv_sec += 1;
            ts.tv_nsec -= 1000000000L;
        }

        while (sem_timedwait(&sem_, &ts) != 0)
        {
            if (errno != EINTR)
            {
                return false;
            }
        }
        return true;
    }

    int PosixSemaphore::value() noexcept
    {
        if (!initialized_)
        {
            return -1;
        }

        int currentValue = 0;
        if (sem_getvalue(&sem_, &currentValue) != 0)
        {
            return -1;
        }

        return currentValue;
    }

    ReadWriteLock::ReadWriteLock()
    {
        pthread_rwlock_init(&rwlock_, nullptr);
    }

    ReadWriteLock::~ReadWriteLock()
    {
        pthread_rwlock_destroy(&rwlock_);
    }

    void ReadWriteLock::lockRead() noexcept
    {
        pthread_rwlock_rdlock(&rwlock_);
    }

    void ReadWriteLock::lockWrite() noexcept
    {
        pthread_rwlock_wrlock(&rwlock_);
    }

    void ReadWriteLock::unlock() noexcept
    {
        pthread_rwlock_unlock(&rwlock_);
    }

    ThreadBarrier::ThreadBarrier(std::size_t participantCount)
        : threshold_(participantCount > 0 ? participantCount : 1),
          count_(0),
          generation_(0)
    {
        pthread_mutex_init(&mutex_, nullptr);
        pthread_cond_init(&cond_, nullptr);
    }

    ThreadBarrier::~ThreadBarrier()
    {
        pthread_cond_destroy(&cond_);
        pthread_mutex_destroy(&mutex_);
    }

    void ThreadBarrier::arriveAndWait()
    {
        pthread_mutex_lock(&mutex_);
        const std::size_t currentGen = generation_;
        ++count_;
        if (count_ >= threshold_)
        {
            count_ = 0;
            ++generation_;
            pthread_cond_broadcast(&cond_);
        }
        else
        {
            while (currentGen == generation_)
            {
                pthread_cond_wait(&cond_, &mutex_);
            }
        }
        pthread_mutex_unlock(&mutex_);
    }

} // namespace elevator::sync
