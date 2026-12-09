#pragma once
#include "kernel_usb.hpp"
#include "stock_board.hpp"
#include <IOKit/IOLocks.h>
#include <IOKit/IOEventSource.h>
#include <IOKit/IOWorkLoop.h>
class OctoWorkSource;

// One board owns its pipes, two transfer buffers, sequence and pending lists.
// All USB I/O and descriptor callbacks run outside the submission spin lock.
class OctoTransport {
public:
    explicit OctoTransport(UsbOctoDevice& owner) : board(owner) {}
    IOReturn open(IOService&, IOUSBHostInterface&, UAUsbDevice&);
    void queue(unsigned index, CDMADescriptor *tx, CDMADescriptor *rx);
    int begin();
    int finishStartup();
    void publishResult(IOService& service) const;
    void pause(unsigned reason);
    void requestMeter(unsigned index);
    bool copyVersions(uint32_t (&out)[3]) const { return usb.copyVersions(out); }
    void close();
    ~OctoTransport();
private:
    friend class OctoWorkSource;
    static int write(void *, const UsbCommandFrame&, size_t);
    void run();
    void drain();
    static void readComplete(void *, void *, IOReturn, uint32_t);
    int collectRead();
    int armRead();
    void stopRead();
    enum FaultSite { noFault, pauseBusy, queueIn, queueOut };
    struct FirstFault {
        FaultSite site = noFault;
        uint64_t tick = 0;
        unsigned detail = 0, queuedIn = 0, queuedOut = 0, heldIn = 0, heldOut = 0;
        unsigned readPhase = 0, writing = 0, busy = 0, uaFrames[12]{};
    } firstFault;
    bool recordFaultLocked(FaultSite, unsigned detail);
    void finishFaultTrace();
    bool faultTraceReady = false;
    void publishFirstFault();
    unsigned retainedIn = 0, retainedOut = 0;
    unsigned usbReadPhase = 0, usbWriting = 0;
    IOLock *readLock = nullptr;
    bool reading = false, readDone = false;
    IOReturn readStatus = kIOReturnSuccess;
    uint32_t readBytes = 0;
    IOService *service = nullptr;
    UsbOctoDevice& board;
    UsbBoardInterface usb;
    IOSimpleLock *lock = nullptr;
    OctoWorkSource *worker = nullptr;
    IOWorkLoop *loop = nullptr;
    bool installed = false, busy = false;
    IOBufferMemoryDescriptor *in = nullptr, *out = nullptr;
    UsbDescriptorQueue postedIn[8], postedOut[8], activeOut[8];
    UsbReplies replies{0};
    unsigned offset[8]{}, meterRequests = 0;
    uint64_t nextMeter[8]{};
    uint8_t sequence = 0;
    uint32_t txFrames = 0, rxBytes = 0;
    int transferError = 0;
    unsigned rejectedSubmissions = 0;
    bool diagnosticPending = false, faultReported = false;
    enum State { starting, idle, online, failed, closing } state = starting;
};
