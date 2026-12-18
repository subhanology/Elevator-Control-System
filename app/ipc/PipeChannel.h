#pragma once

#include "common/IPCProtocol.h"

namespace elevator::ipc {

enum class ChannelPollStatus {
    MESSAGE_READY = 0,
    TIMEOUT = 1,
    CLOSED_OR_EOF = 2,
    INVALID_FRAME = 3,
    IO_ERROR = 4
};

class PipeChannel {
public:
    PipeChannel() noexcept;
    ~PipeChannel();

    PipeChannel(const PipeChannel&) = delete;
    PipeChannel& operator=(const PipeChannel&) = delete;

    PipeChannel(PipeChannel&& other) noexcept;
    PipeChannel& operator=(PipeChannel&& other) noexcept;

    bool create();
    static PipeChannel adoptEnds(int readFd, int writeFd) noexcept;

    int readFd() const noexcept { return readFd_; }
    int writeFd() const noexcept { return writeFd_; }

    void closeRead() noexcept;
    void closeWrite() noexcept;
    void closeAll() noexcept;

    bool send(const IPCEnvelope& envelope) const;
    ChannelPollStatus receive(IPCEnvelope& outEnvelope, int timeoutMs) const;

private:
    int readFd_;
    int writeFd_;
};

}  // namespace elevator::ipc
