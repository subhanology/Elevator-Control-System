#pragma once

#include <string>

#include "common/IPCProtocol.h"
#include "ipc/PipeChannel.h"

namespace elevator::ipc {

class NamedFifo {
public:
    explicit NamedFifo(std::string path = "");
    ~NamedFifo();

    NamedFifo(const NamedFifo&) = delete;
    NamedFifo& operator=(const NamedFifo&) = delete;

    NamedFifo(NamedFifo&& other) noexcept;
    NamedFifo& operator=(NamedFifo&& other) noexcept;

    bool createNode() const;
    bool openForRead();
    bool openForWrite(int connectTimeoutMs = 1000);

    bool send(const IPCEnvelope& envelope) const;
    ChannelPollStatus receive(IPCEnvelope& outEnvelope, int timeoutMs) const;

    void closeFd() noexcept;
    void unlinkNode() const noexcept;

    bool isOpen() const noexcept { return fd_ >= 0; }
    const std::string& path() const noexcept { return path_; }

private:
    std::string path_;
    int fd_;
    bool isWriter_;
};

}  // namespace elevator::ipc
