#include "ipc/NamedFifo.h"
#include "ipc/PipeChannel.h"
#include "signals/SignalHandler.h"
#include <cassert>
#include <cstdlib>
#include <csignal>
#include <iostream>
#include <sys/wait.h>
#include <unistd.h>
using namespace elevator;
using namespace elevator::ipc;

int main() {
    assert(signals::SignalHandler::installHandlers());
    char path[] = "/tmp/dispatch-XXXXXX";
    assert(mkdtemp(path));
    std::string dir(path);
    NamedFifo cars(dir+"/disp_to_car.fifo"), hall(dir+"/ext_to_disp.fifo"),
              updates(dir+"/car_to_disp.fifo"), alerts(dir+"/energy_to_disp.fifo");
    for (auto f : {&cars,&hall,&updates,&alerts}) assert(f->createNode());
    PipeChannel cmd, result;
    assert(cmd.create() && result.create());
    auto child = fork();
    assert(child >= 0);
    if (!child) {
        cmd.closeWrite();
        result.closeRead();
        execl("./elevator_module_proc","elevator_module_proc","--module","dispatcher",
              "--pipe-read",std::to_string(cmd.readFd()).c_str(),
              "--pipe-write",std::to_string(result.writeFd()).c_str(),
              "--ipc-dir",path,static_cast<char*>(nullptr));
        _exit(127);
    }
    cmd.closeRead();
    result.closeWrite();
    assert(cars.openForRead() && hall.openForWrite(3000));
    IPCEnvelope msg{};
    assert(result.receive(msg,4000)==ChannelPollStatus::MESSAGE_READY);
    assert(msg.header.type==MessageType::PROCESS_READY);
    cars.closeFd();
    auto request=makeEnvelope(MessageType::HALL_REQUEST_SUBMIT,ModuleId::GUI,ModuleId::DISPATCHER);
    request.payload.hallSubmit.floor=4;
    request.payload.hallSubmit.direction=Direction::UP;
    assert(hall.send(request));
    bool assigned=false, retried=false;
    uint64_t id=0;
    for (int i=0;i<60 && !retried;++i) {
        if (result.receive(msg,100)!=ChannelPollStatus::MESSAGE_READY ||
            msg.header.type!=MessageType::DISPATCHER_REQUEST_UPDATE) continue;
        auto update=msg.payload.dispatcherRequestUpdate;
        if (!id) id=update.requestId;
        assert(id==update.requestId);
        if (update.status==1) assigned=true;
        else if (assigned && update.status==0) retried=true;
    }
    assert(retried && cars.openForRead());
    bool delivered=false;
    for (int i=0;i<60 && !delivered;++i) {
        while (result.receive(msg,0)==ChannelPollStatus::MESSAGE_READY) {}
        if (cars.receive(msg,100)==ChannelPollStatus::MESSAGE_READY)
            delivered=msg.header.type==MessageType::HALL_REQUEST_ASSIGN &&
                msg.payload.hallAssign.requestId==id;
    }
    assert(cmd.send(makeEnvelope(MessageType::SHUTDOWN_COMMAND,ModuleId::SUPERVISOR,ModuleId::DISPATCHER)));
    int status=0;
    assert(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
    for (auto f : {&cars,&hall,&updates,&alerts}) f->unlinkNode();
    assert(rmdir(path)==0);
    assert(delivered);
    std::cout<<"PASS: broken assignment FIFO, same request delivered after reopening\n";
}
