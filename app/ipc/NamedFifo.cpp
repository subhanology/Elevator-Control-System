#include "ipc/NamedFifo.h"

#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace elevator::ipc {

NamedFifo::NamedFifo(std::string path)
    : path_(std::move(path)), fd_(-1), isWriter_(false) {}

NamedFifo::~NamedFifo() {
    closeFd();
}

NamedFifo::NamedFifo(NamedFifo&& other) noexcept
    : path_(std::move(other.path_)), fd_(other.fd_), isWriter_(other.isWriter_) {
    other.fd_ = -1;
}

NamedFifo& NamedFifo::operator=(NamedFifo&& other) noexcept {
    if (this != &other) {
        closeFd();
        path_ = std::move(other.path_);
        fd_ = other.fd_;
        isWriter_ = other.isWriter_;
        other.fd_ = -1;
    }
    return *this;
}

bool NamedFifo::createNode() const {
    if (path_.empty()) {
        return false;
    }
    if (::mkfifo(path_.c_str(), 0666) == 0) {
        return true;
    }
    return errno == EEXIST;
}

bool NamedFifo::openForRead() {
    closeFd();
    if (path_.empty()) {
        return false;
    }
    // Open O_RDWR | O_NONBLOCK so reader never blocks on startup and avoids spurious EOF when writers connect later
    const int opened = ::open(path_.c_str(), O_RDWR | O_NONBLOCK);
    if (opened < 0) {
        return false;
    }
    fd_ = opened;
    isWriter_ = false;
    return true;
}

bool NamedFifo::openForWrite(int connectTimeoutMs) {
    closeFd();
    if (path_.empty()) {
        return false;
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(connectTimeoutMs);

    while (true) {
        const int opened = ::open(path_.c_str(), O_WRONLY | O_NONBLOCK);
        if (opened >= 0) {
            fd_ = opened;
            isWriter_ = true;
            return true;
        }
        if (errno != ENXIO && errno != EINTR) {
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

bool NamedFifo::send(const IPCEnvelope& envelope) const {
    if (fd_ < 0 || !isWriter_ || !isValidEnvelope(envelope)) {
        return false;
    }

    const auto* raw = reinterpret_cast<const uint8_t*>(&envelope);
    std::size_t totalWritten = 0;

    while (totalWritten < sizeof(IPCEnvelope)) {
        const ssize_t n = ::write(fd_,
                                  raw + totalWritten,
                                  sizeof(IPCEnvelope) - totalWritten);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                struct pollfd pfd {};
                pfd.fd = fd_;
                pfd.events = POLLOUT;
                ::poll(&pfd, 1, 50);
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        totalWritten += static_cast<std::size_t>(n);
    }
    return true;
}

ChannelPollStatus NamedFifo::receive(IPCEnvelope& outEnvelope, int timeoutMs) const {
    if (fd_ < 0 || isWriter_) {
        return ChannelPollStatus::IO_ERROR;
    }

    struct pollfd pfd {};
    pfd.fd = fd_;
    pfd.events = POLLIN;

    int pollRc = 0;
    do {
        pollRc = ::poll(&pfd, 1, timeoutMs);
    } while (pollRc < 0 && errno == EINTR);

    if (pollRc == 0) {
        return ChannelPollStatus::TIMEOUT;
    }
    if (pollRc < 0) {
        return ChannelPollStatus::IO_ERROR;
    }
    if ((pfd.revents & POLLNVAL) != 0 || (pfd.revents & POLLERR) != 0) {
        return ChannelPollStatus::IO_ERROR;
    }
    if ((pfd.revents & POLLIN) == 0) {
        return ChannelPollStatus::TIMEOUT;
    }

    IPCEnvelope temp{};
    auto* raw = reinterpret_cast<uint8_t*>(&temp);
    std::size_t totalRead = 0;

    while (totalRead < sizeof(IPCEnvelope)) {
        const ssize_t n = ::read(fd_,
                                 raw + totalRead,
                                 sizeof(IPCEnvelope) - totalRead);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                struct pollfd waitMore {};
                waitMore.fd = fd_;
                waitMore.events = POLLIN;
                const int w = ::poll(&waitMore, 1, 50);
                if (w <= 0) {
                    return ChannelPollStatus::INVALID_FRAME;
                }
                continue;
            }
            return ChannelPollStatus::IO_ERROR;
        }
        if (n == 0) {
            return (totalRead == 0)
                       ? ChannelPollStatus::CLOSED_OR_EOF
                       : ChannelPollStatus::INVALID_FRAME;
        }
        totalRead += static_cast<std::size_t>(n);
    }

    if (!isValidEnvelope(temp)) {
        return ChannelPollStatus::INVALID_FRAME;
    }

    outEnvelope = temp;
    return ChannelPollStatus::MESSAGE_READY;
}

void NamedFifo::closeFd() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

void NamedFifo::unlinkNode() const noexcept {
    if (!path_.empty()) {
        ::unlink(path_.c_str());
    }
}

}  // namespace elevator::ipc
