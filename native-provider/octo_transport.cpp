#include "octo_transport.hpp"
#include <kern/clock.h>
#include <libkern/OSDebug.h>
#include <ptrauth.h>

// Symbol and __text limits in the existing UUID-pinned UA build 464.
extern "C" void stockDescriptorAddRef() asm("__ZN14CDMADescriptor6AddRefEv");

class OctoWorkSource : public IOEventSource {
    OSDeclareDefaultStructors(OctoWorkSource)
public:
    bool configure(IOService& client, OctoTransport& owner) {
        transport = &owner;
        return init(&client);
    }
    void request() { signalWorkAvailable(); }
private:
    bool checkForWork() override {
        transport->run();
        return false;
    }
    OctoTransport *transport;
};
OSDefineMetaClassAndStructors(OctoWorkSource, IOEventSource)

IOReturn OctoTransport::open(IOService& client, IOUSBHostInterface& iface, UAUsbDevice& inventory)
{
    if (lock) return kIOReturnStillOpen;
    IOReturn status = usb.open(client, iface, inventory);
    if (status) return status;
    if (!replies.configure(inventory.dsp_count)) {
        usb.close();
        return kIOReturnUnsupported;
    }
    service = &client; // Retained by the board throughout the work-loop lifetime.
    if (replies.count() == 8) {
        for (unsigned i = 0; i < replies.count(); ++i) {
            postedIn[i].countRetained(retainedIn);
            postedOut[i].countRetained(retainedOut);
        }
    }
    lock = IOSimpleLockAlloc();
    readLock = IOLockAlloc();
    out = IOBufferMemoryDescriptor::withCapacity(1024, kIODirectionOut);
    in = IOBufferMemoryDescriptor::withCapacity(1024, kIODirectionIn);
    loop = IOWorkLoop::workLoop();
    worker = new OctoWorkSource;
    if (!lock || !readLock || !out || !in || !loop || !worker || !worker->configure(client, *this)) {
        close();
        return kIOReturnNoMemory;
    }
    // An installed event source may run even before our first request().
    // Keep it off the loop while attach owns the startup descriptors.
    return kIOReturnSuccess;
}

int OctoTransport::begin()
{
    if (!lock) return -92;
    auto irq = IOSimpleLockLockDisableInterrupt(lock);
    int result = 0;
    if (state == idle) {
        // A UA session stop does not reset either endpoint or the FX3.
        state = online;
    } else if (state != online) {
        result = -92;
        diagnosticPending = true;
        worker->request();
    }
    // Stock callers can start an already connected board. Preserve the USB
    // sequence and pending work. _connectToDsps owns its own connected flag.
    IOSimpleLockUnlockEnableInterrupt(lock, irq);
    return result;
}

void OctoTransport::queue(unsigned index, CDMADescriptor *tx, CDMADescriptor *rx)
{
    if (!lock || index >= replies.count()) return;
    bool trace = false;
    auto irq = IOSimpleLockLockDisableInterrupt(lock);
    if (state == starting) {
        // Private board, before AddDevice. The stock function submits in
        // index order; hold its descriptors until every core has submitted.
        if (rx || !tx || !postedOut[index].append(tx)) state = failed;
    } else if (state == online) {
        busy = true;
        if (!postedIn[index].append(rx)) {
            trace = recordFaultLocked(queueIn, index);
            state = failed;
        } else if (!postedOut[index].append(tx)) {
            trace = recordFaultLocked(queueOut, index);
            state = failed;
        }
        worker->request();
    } else if (state != closing) {
        ++rejectedSubmissions;
        diagnosticPending = true;
        worker->request();
    }
    IOSimpleLockUnlockEnableInterrupt(lock, irq);
    if (trace) finishFaultTrace();
}

int OctoTransport::finishStartup()
{
    // Called once under the service's attachment gate. The board has not
    // entered AddDevice and the worker cannot yet take postedOut.
    if (state != starting) return -8;
    int result = sendUsbStartup(postedOut, replies.count(), sequence, write, this);
    if (!result) {
        // An immediate checkForWork must see completed startup and online
        // state. Install before returning to the hardware authorisation call.
        state = online;
        result = loop->addEventSource(worker);
        installed = result == kIOReturnSuccess;
    }
    if (result) {
        transferError = result;
        state = failed;
    }
    return result;
}

void OctoTransport::publishResult(IOService& service) const
{
    // Called by the work loop, or after a failed attach has joined it.
    service.setProperty("UADUSBTxFrames", txFrames, 32);
    service.setProperty("UADUSBRxBytes", rxBytes, 32);
    service.setProperty("UADUSBTransferStatus", static_cast<uint32_t>(transferError), 32);
}

// Only the online -> failed edge is of interest. The submit lock serializes
// that edge with pause and queue. Save it before cancellation returns ownership.
bool OctoTransport::recordFaultLocked(FaultSite site, unsigned detail)
{
    if (replies.count() != 8 || firstFault.site != noFault) return false;
    auto& f = firstFault;
    clock_get_uptime(&f.tick);
    f.site = site;
    f.detail = detail; // StopTransport reason or QueueDescriptors DSP index
    f.busy = busy;
    for (unsigned i = 0; i < replies.count(); ++i) {
        if (!postedIn[i].empty()) f.queuedIn |= 1u << i;
        if (!postedOut[i].empty()) f.queuedOut |= 1u << i;
    }
    f.heldIn = __atomic_load_n(&retainedIn, __ATOMIC_RELAXED);
    f.heldOut = __atomic_load_n(&retainedOut, __ATOMIC_RELAXED);
    f.readPhase = __atomic_load_n(&usbReadPhase, __ATOMIC_RELAXED);
    f.writing = __atomic_load_n(&usbWriting, __ATOMIC_RELAXED);
    return true;
}

void OctoTransport::finishFaultTrace()
{
    // Still on the initiating UA call stack, outside the provider spin lock.
    void *frames[32];
    const unsigned n = OSBacktrace(frames, 32);
    uintptr_t base = reinterpret_cast<uintptr_t>(ptrauth_strip(&stockDescriptorAddRef, ptrauth_key_function_pointer)) - 0x1f7c0;
    for (unsigned i = 0, j = 0; i < n && j < 12; ++i) {
        uintptr_t pc = reinterpret_cast<uintptr_t>(ptrauth_strip(frames[i], ptrauth_key_return_address)) - base;
        if (pc >= 0x8000 && pc < 0x54dd4) firstFault.uaFrames[j++] = static_cast<unsigned>(pc);
    }
    auto irq = IOSimpleLockLockDisableInterrupt(lock);
    faultTraceReady = true;
    worker->request();
    IOSimpleLockUnlockEnableInterrupt(lock, irq);
}

void OctoTransport::publishFirstFault()
{
    auto& f = firstFault;
    char line[360];
    snprintf(line, sizeof(line), "%s detail=%u tick=%llu busy=%u postedIn=%#x postedOut=%#x heldIn=%u heldOut=%u usbRead=%u usbWrite=%u",
             f.site == pauseBusy ? "StopTransport" : f.site == queueIn ? "QueueDescriptors.IN" : "QueueDescriptors.OUT",
             f.detail, f.tick, f.busy, f.queuedIn, f.queuedOut, f.heldIn, f.heldOut, f.readPhase, f.writing);
    service->setProperty("UADUSBFirstTransportFault", line);
    service->setProperty("UADUSBFirstFaultUAOffsets", f.uaFrames, sizeof(f.uaFrames));
}

void OctoTransport::requestMeter(unsigned index)
{
    if (!lock || index >= replies.count()) return;
    uint64_t now, next;
    clock_get_uptime(&now);
    clock_interval_to_deadline(100, kMillisecondScale, &next);
    auto irq = IOSimpleLockLockDisableInterrupt(lock);
    if (state == online && now >= nextMeter[index]) {
        nextMeter[index] = next;
        meterRequests |= 1u << index;
        worker->request();
    }
    IOSimpleLockUnlockEnableInterrupt(lock, irq);
}

int OctoTransport::write(void *context, const UsbCommandFrame& f, size_t size)
{
    auto& t = *static_cast<OctoTransport *>(context);
    __atomic_store_n(&t.usbWriting, 1u, __ATOMIC_RELAXED);
    int result = t.usb.send(*t.out, f, static_cast<unsigned>(size));
    __atomic_store_n(&t.usbWriting, 0u, __ATOMIC_RELAXED);
    if (!result) ++t.txFrames;
    return result;
}

void OctoTransport::readComplete(void *context, void *, IOReturn status, uint32_t bytes)
{
    auto& t = *static_cast<OctoTransport *>(context);
    IOLockLock(t.readLock);
    t.readStatus = status;
    t.readBytes = bytes;
    t.readDone = true;
    t.reading = false;
    __atomic_store_n(&t.usbReadPhase, 2u, __ATOMIC_RELAXED); // returned, awaiting collection
    auto irq = IOSimpleLockLockDisableInterrupt(t.lock);
    if (t.state == online) t.worker->request();
    IOSimpleLockUnlockEnableInterrupt(t.lock, irq);
    IOLockWakeup(t.readLock, &t.reading, false);
    IOLockUnlock(t.readLock);
}

int OctoTransport::collectRead()
{
    IOLockLock(readLock);
    const bool done = readDone;
    const IOReturn status = readStatus;
    const auto count = readBytes;
    readDone = false;
    if (done) __atomic_store_n(&usbReadPhase, 0u, __ATOMIC_RELAXED);
    IOLockUnlock(readLock);
    if (!done || status) return done ? status : 0;
    if (count > in->getLength() || count % sizeof(uint32_t)) return kIOReturnUnderrun;
    auto words = static_cast<const uint32_t *>(in->getBytesNoCopy());
    if (!words) return kIOReturnNoMemory;
    rxBytes += count;
    return replies.accept(words, count / sizeof(*words));
}

int OctoTransport::armRead()
{
    // A zero-word fence has no USB response of its own.
    if (!replies.expectsData()) return 0;
    IOLockLock(readLock);
    if (reading || readDone) {
        IOLockUnlock(readLock);
        return 0;
    }
    reading = true;
    __atomic_store_n(&usbReadPhase, 1u, __ATOMIC_RELAXED); // submission through completion
    IOLockUnlock(readLock);
    IOUSBHostCompletion completion{this, readComplete, nullptr};
    int status = usb.submitRead(*in, completion);
    if (status) {
        IOLockLock(readLock);
        reading = false;
        __atomic_store_n(&usbReadPhase, 0u, __ATOMIC_RELAXED);
        IOLockUnlock(readLock);
    }
    return status;
}

void OctoTransport::stopRead()
{
    if (!readLock) return;
    IOLockLock(readLock);
    if (reading) {
        IOLockUnlock(readLock);
        usb.abortRead();
        IOLockLock(readLock);
        while (reading) IOLockSleep(readLock, &reading, THREAD_UNINT);
    }
    readDone = false;
    __atomic_store_n(&usbReadPhase, 0u, __ATOMIC_RELAXED);
    IOLockUnlock(readLock);
}

void OctoTransport::drain()
{
    stopRead();
    replies.cancel();
    for (unsigned i = 0; i < replies.count(); ++i) {
        postedIn[i].cancel();
        postedOut[i].cancel();
        activeOut[i].cancel();
        offset[i] = 0;
    }
}

void OctoTransport::run()
{
    UsbDescriptorQueue received[8];
    auto irq = IOSimpleLockLockDisableInterrupt(lock);
    bool active = state == online;
    for (unsigned i = 0; i < replies.count(); ++i) {
        received[i].takeFrom(postedIn[i]);
        activeOut[i].takeFrom(postedOut[i]);
    }
    IOSimpleLockUnlockEnableInterrupt(lock, irq);
    int error = 0;
    bool moreWrites = false;
    for (unsigned i = 0; i < replies.count(); ++i) {
        if (!active || error) received[i].cancel();
        else error = replies.postRetained(i, received[i]);
    }
    if (active && !error) error = collectRead();
    if (active && !error) error = armRead();
    // Round-robin service limits one busy core to one USB request per pass.
    for (unsigned i = 0; active && !error && i < replies.count(); ++i) {
        if (!activeOut[i].empty()) {
            error = activeOut[i].sendFrame(i, sequence, offset[i], write, this);
            moreWrites |= !activeOut[i].empty();
        }
    }
    irq = IOSimpleLockLockDisableInterrupt(lock);
    if (error && state != closing) {
        if (!transferError) transferError = error;
        state = failed;
    }
    active = state == online;
    const bool failedEpoch = state == failed;
    const bool draining = state == failed || state == closing;
    const bool report = error || diagnosticPending || (failedEpoch && !faultReported);
    const bool publishFault = faultTraceReady;
    faultTraceReady = false;
    const unsigned reportedState = state, rejected = rejectedSubmissions;
    diagnosticPending = false;
    if (failedEpoch) faultReported = true;
    if (active) {
        busy = moreWrites || replies.pending();
        for (unsigned i = 0; !busy && i < replies.count(); ++i)
            busy = !postedIn[i].empty() || !postedOut[i].empty();
    }
    int meter = -1;
    if (active && !busy && meterRequests) {
        meter = __builtin_ctz(meterRequests);
        meterRequests &= ~(1u << meter);
    }
    if (active && (moreWrites || (!busy && meterRequests))) worker->request();
    IOSimpleLockUnlockEnableInterrupt(lock, irq);
    if (publishFault && service) publishFirstFault();
    if (report && service) {
        publishResult(*service);
        service->setProperty("UADUSBTransportState", reportedState, 32);
        service->setProperty("UADUSBRejectedSubmissions", rejected, 32);
    }
    if (meter >= 0) {
        // USB control transfers can sleep. Keep them off UA's property caller
        // and give pending command and reply descriptors priority.
        uint32_t status, level;
        auto *core = static_cast<UsbResourceDSP *>(board.DSP(static_cast<unsigned>(meter)));
        if (core && !usb.readMeter(static_cast<unsigned>(meter), status, level))
            core->updateMeter(status, level);
    }
    if (draining) {
        drain();
        if (error || failedEpoch) board.SetAllocationErrorDisabled();
    }
}

void OctoTransport::pause(unsigned reason)
{
    if (!lock) return;
    bool trace = false;
    auto irq = IOSimpleLockLockDisableInterrupt(lock);
    if (state == online) {
        // If the host discarded an unacknowledged request, a subsequent
        // reply belongs to the old epoch. Require a new physical attachment.
        // CDeviceManager::SessionStarting(1) can immediately follow stop
        // with start on this same thread. Both calls ignore a worker deadline.
        // With no outstanding work there is nothing to drain. Keep both wire
        // sequences on this live USB attachment; only detach creates a new one.
        if (busy) trace = recordFaultLocked(pauseBusy, reason);
        state = busy ? failed : idle;
        if (busy) worker->request();
    }
    IOSimpleLockUnlockEnableInterrupt(lock, irq);
    if (trace) finishFaultTrace();
}

void OctoTransport::close()
{
    if (lock) {
        auto irq = IOSimpleLockLockDisableInterrupt(lock);
        state = closing;
        IOSimpleLockUnlockEnableInterrupt(lock, irq);
    }
    if (installed) {
        // removeEventSource gates against an in-flight checkForWork on this
        // board's private loop. This is called outside every UA callback.
        loop->removeEventSource(worker);
        installed = false;
    }
    drain();
    usb.close();
    if (in) { in->release(); in = nullptr; }
    if (out) { out->release(); out = nullptr; }
}

OctoTransport::~OctoTransport()
{
    close();
    if (worker) worker->release();
    if (loop) loop->release();
    if (lock) IOSimpleLockFree(lock);
    if (readLock) IOLockFree(readLock);
}
