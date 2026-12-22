#include "ipc/PipeChannel.h"

#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <cstring>
#include <poll.h>
#include <unistd.h>

namespace elevator::ipc {

PipeChannel::PipeChannel() noexcept
    : readFd_(-1), writeFd_(-1) {}

PipeChannel::~PipeChannel() {
    closeAll();
}

PipeChannel::PipeChannel(PipeChannel&& other) noexcept
    : readFd_(other.readFd_), writeFd_(other.writeFd_) {
    other.readFd_ = -1;
    other.writeFd_ = -1;
}

PipeChannel& PipeChannel::operator=(PipeChannel&& other) noexcept {
    if (this != &other) {
        closeAll();
        readFd_ = other.readFd_;
        writeFd_ = other.writeFd_;
        other.readFd_ = -1;
        other.writeFd_ = -1;
    }
    return *this;
}

bool PipeChannel::create() {
    closeAll();
    int fds[2] = {-1, -1};
    if (::pipe(fds) != 0) {
        return false;
    }
    readFd_ = fds[0];
    writeFd_ = fds[1];
    return true;
}

PipeChannel PipeChannel::adoptEnds(int readFd, int writeFd) noexcept {
    PipeChannel ch;
    ch.readFd_ = readFd;
    ch.writeFd_ = writeFd;
    return ch;
}

void PipeChannel::closeRead() noexcept {
    if (readFd_ >= 0) {
        ::close(readFd_);
        readFd_ = -1;
    }
}

void PipeChannel::closeWrite() noexcept {
    if (writeFd_ >= 0) {
        ::close(writeFd_);
        writeFd_ = -1;
    }
}

void PipeChannel::closeAll() noexcept {
    closeRead();
    closeWrite();
}

bool PipeChannel::send(const IPCEnvelope& envelope) const {
    if (writeFd_ < 0 || !isValidEnvelope(envelope)) {
        return false;
    }

    const int flags = ::fcntl(writeFd_, F_GETFL);
    if (flags < 0 || ::fcntl(writeFd_, F_SETFL, flags | O_NONBLOCK) < 0)
        return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    do {
        const ssize_t n = ::write(writeFd_, &envelope, sizeof(envelope));
        if (n == static_cast<ssize_t>(sizeof(envelope))) return true;
        // Frames fit PIPE_BUF and are written atomically.
        if (n >= 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK))
            return false;
        struct pollfd pfd { writeFd_, POLLOUT, 0 };
        if (::poll(&pfd, 1, 10) > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)))
            return false;
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

ChannelPollStatus PipeChannel::receive(IPCEnvelope& outEnvelope, int timeoutMs) const {
    if (readFd_ < 0) {
        return ChannelPollStatus::IO_ERROR;
    }

    struct pollfd pfd {};
    pfd.fd = readFd_;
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
    if ((pfd.revents & POLLNVAL) != 0) {
        return ChannelPollStatus::IO_ERROR;
    }
    if ((pfd.revents & POLLIN) == 0 && (pfd.revents & POLLHUP) != 0) {
        return ChannelPollStatus::CLOSED_OR_EOF;
    }

    IPCEnvelope temp{};
    auto* raw = reinterpret_cast<uint8_t*>(&temp);
    std::size_t totalRead = 0;

    while (totalRead < sizeof(IPCEnvelope)) {
        const ssize_t n = ::read(readFd_,
                                 raw + totalRead,
                                 sizeof(IPCEnvelope) - totalRead);
        if (n < 0) {
            if (errno == EINTR) {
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

}  // namespace elevator::ipc
