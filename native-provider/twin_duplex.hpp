#pragma once
#include "twin_audio.hpp"
#include "kernel_usb.hpp"
#include <IOKit/IOLocks.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOEventSource.h>

class TwinAudioWork;
class TwinStallLog;
class TwinDuplex {
public:
    int initialize(IOService&, IOUSBHostInterface&, IUAD2AudioExtension&, const TwinAudioCatalog&);
    ~TwinDuplex();
    int prepare();
    bool beginClockChange();
    void finishClockChange(unsigned hz,const TwinAudioCatalog& layout);
    int start(unsigned long long *);
    int stop(unsigned long long *);
    void disconnect();
    int info(UAD2AudioTransportInfo *);
    unsigned position() const { return __atomic_load_n(&samplePosition, __ATOMIC_ACQUIRE); }
    void setNotifications(AudioCallback, void *);
    void setCallback(AudioCallback, void *);
    void setPeriod(unsigned frames,bool enabled);
    void enablePeriod();
    unsigned error() const { return __atomic_load_n(&ioError, __ATOMIC_ACQUIRE); }
private:
    friend class TwinAudioWork;
    static constexpr unsigned packets = 8, depth = 8, ring = 8192;
    struct Slot {
        IOBufferMemoryDescriptor *buffer = nullptr;
        IOUSBHostIsochronousTransaction list[packets]{};
        IOUSBHostIsochronousTransactionCompletion callback{};
        unsigned direction = 0, index = 0;
        bool pending = false, done = false;
        IOReturn status = kIOReturnSuccess;
    };
    struct Stream {
        IOUSBHostInterface *iface = nullptr;
        IOUSBHostPipe *pipe = nullptr;
        CUAOS::DMABuffer *native = nullptr;
        unsigned char *samples = nullptr;
        unsigned stride = 0, packetCapacity = 0, cursor = 0;
        unsigned ringStride = 0;
        const uint8_t *ringChannel = nullptr;
        bool opened = false, alternateSet = false;
        Slot slots[depth];
    } stream[2];
    void work();
    bool submit(unsigned direction, unsigned index, IOReturn *failure=nullptr);
    bool submitPair(unsigned index);
    bool awaitOutstandingPairs(unsigned index,uint64_t waitMs,bool captureAccepted);
    bool resumeLatePair(unsigned index,uint64_t requested,uint64_t outputFrame,bool captureAccepted);
    bool readyToRetire(unsigned index) const;
    unsigned captureOnlySlot=depth; // received IN whose matching OUT was refused
    void recordLateDecision(uint64_t refused,uint64_t before,uint64_t after,uint64_t selected,bool drained);
    Slot *lateWaitSlot=nullptr; // state lock, only while the worker awaits prior USB ownership
    bool validPair(unsigned index,bool captureOnly=false) const;
    bool retire(unsigned index);
    bool releaseInterfaces();
    void stopLocked();
    static void completed(void *, void *, IOReturn, IOUSBHostIsochronousTransaction *);
    void serviceNotification();
    static void notificationCompleted(void *, void *, IOReturn, uint32_t);
    IOUSBHostPipe *interruptPipe = nullptr;
    IOBufferMemoryDescriptor *interruptBuffer = nullptr;
    IOUSBHostCompletion interruptCompletion{};
    AudioCallback notification = nullptr;
    void *notificationContext = nullptr;
    bool interruptPending = false, interruptReady = false, interruptStopped = false;
    IOReturn interruptStatus = kIOReturnSuccess;
    uint32_t interruptBytes = 0, eventCount = 0;
    IOService *client = nullptr;
    IOUSBHostInterface *control = nullptr;
    IUAD2AudioExtension *extension = nullptr;
    TwinStreamFormat formats[2]{};
    IOLock *lifecycle = nullptr, *state = nullptr;
    IOWorkLoop *loop = nullptr;
    TwinAudioWork *worker = nullptr;
    TwinStallLog *diagnostics = nullptr;
    bool installed = false, running = false, working = false, disconnected = false;
    bool timerEnabled = false, inCallback = false;
    unsigned nominalHz=0;
    uint16_t streamClockIndex=0;
    unsigned emptyBatches = 0, silentRefills = 0;
    unsigned head = 0, samplePosition = 0, ioError = 0, period = 0;
    unsigned long long captureFrames = 0, nextFrame[2]{};
    AudioCallback callback = nullptr;
    void *cookie = nullptr;
};
