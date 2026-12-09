#include "twin_duplex.hpp"
#include "twin_audio_usb.hpp"
#include "twin_packets.h"
#include "twin_stall.hpp"
#include <kern/clock.h>
#include <libkern/c++/OSData.h>

// IORegistry retains this object independently of the duplex instance. Its lock
// protects only bounded scalar updates and copies, never USB, UA or serialization.
class TwinStallLog : public OSObject {
    OSDeclareDefaultStructors(TwinStallLog)
public:
    bool init() override {
        if (!OSObject::init()) return false;
        lock=IOSimpleLockAlloc();
        return lock!=nullptr;
    }
    template<class F> void update(F change) {
        IOSimpleLockLock(lock);
        change(snapshot);
        IOSimpleLockUnlock(lock);
    }
    bool serialize(OSSerialize *serializer) const override {
        TwinStallSnapshot copy;
        IOSimpleLockLock(lock);
        copy=snapshot;
        IOSimpleLockUnlock(lock);
        auto *data=OSData::withBytes(&copy,sizeof(copy));
        if (!data) return false;
        bool ok=data->serialize(serializer);
        data->release();
        return ok;
    }
    void free() override {
        if (lock) IOSimpleLockFree(lock);
        OSObject::free();
    }
private:
    IOSimpleLock *lock=nullptr;
    TwinStallSnapshot snapshot{};
};
OSDefineMetaClassAndStructors(TwinStallLog, OSObject)

#include <libkern/c++/OSIterator.h>

class TwinAudioWork : public IOEventSource {
    OSDeclareDefaultStructors(TwinAudioWork)
public:
    bool setup(IOService& service, TwinDuplex& duplex) { audio = &duplex; return init(&service); }
    void signal() { signalWorkAvailable(); }
    bool stopNotifications() {
        closeGate();
        IOLockLock(audio->state);
        audio->interruptStopped=true;
        audio->notification=nullptr;
        bool pending=audio->interruptPending;
        IOLockUnlock(audio->state);
        openGate();
        return pending;
    }
private:
    bool checkForWork() override { audio->work(); return false; }
    TwinDuplex *audio;
};
OSDefineMetaClassAndStructors(TwinAudioWork, IOEventSource)

int TwinDuplex::initialize(IOService& owner, IOUSBHostInterface& iface,
                           IUAD2AudioExtension& ext, const TwinAudioCatalog& catalog)
{
    if (catalog.count[capture] != 22 || catalog.count[playback] != 10) return -10;
    diagnostics=new TwinStallLog;
    if (!diagnostics || !diagnostics->init() || !owner.setProperty(twinStallKey,diagnostics)) return -1;
    client = &owner;
    control = &iface;
    extension = &ext;
    nominalHz=twin_nominal_hz(catalog.rate);
    streamClockIndex=catalog.streamClockIndex;
    lifecycle = IOLockAlloc();
    state = IOLockAlloc();
    loop = IOWorkLoop::workLoop();
    worker = new TwinAudioWork;
    if (!lifecycle || !state || !loop || !worker || !worker->setup(owner,*this)) return -1;
    for (unsigned d = 0; d < 2; ++d) {
        Stream& s = stream[d];
        formats[d] = catalog.formats[d];
        s.stride = catalog.count[d] * 4;
        s.ringStride = s.stride;
        s.packetCapacity = formats[d].intervalBytes;
        s.native = CUAOS::AllocDMABuffer(0x400000, 2, nullptr, nullptr);
        if (!s.native || !(s.samples = static_cast<unsigned char *>(s.native->VirtualAddr(0)))) return -1;
        __builtin_memset(s.samples,0,0x400000);
    }
    interruptPipe = iface.copyPipe(0x86);
    const auto *ep = interruptPipe ? interruptPipe->getEndpointDescriptor() : nullptr;
    if (ep && ep->bEndpointAddress==0x86 && (ep->bmAttributes & 3)==3 && ep->wMaxPacketSize>=32)
        interruptBuffer = iface.createIOBuffer(kIODirectionIn,32);
    interruptCompletion = {this,notificationCompleted,nullptr};
    if (!interruptBuffer || !interruptBuffer->getBytesNoCopy()) {
        interruptStopped = true;
        owner.setProperty("UADUSBInterruptStatus",static_cast<uint32_t>(kIOReturnNotReady),32);
    }
    installed = loop->addEventSource(worker) == kIOReturnSuccess;
    return installed ? 0 : -1;
}

int TwinDuplex::info(UAD2AudioTransportInfo *out)
{
    if (!out) return -28;
    // The original engine keeps a reference to each DMABuffer via setDMABuffer.
    // Always initialize both buffers even when disconnection is in progress.
    *out = {stream[0].native,stream[1].native,stream[0].ringStride/4,stream[0].ringStride,
            stream[1].ringStride/4,stream[1].ringStride,ring,8,(depth*packets*__atomic_load_n(&nominalHz,__ATOMIC_ACQUIRE)+7999)/8000,0};
    return 0;
}

bool TwinDuplex::beginClockChange()
{
    if (!IOLockTryLock(lifecycle)) return false;
    IOLockLock(state);
    // A failed retirement stops scheduling while other slots can still be
    // owned by USB. Stop drains those completions before clearing ioError.
    bool idle=!running && !working && !disconnected && !error();
    IOLockUnlock(state);
    // Return both prepared alternates to zero before programming the clock.
    if (idle) idle=releaseInterfaces();
    if (!idle) IOLockUnlock(lifecycle);
    return idle;
}

void TwinDuplex::finishClockChange(unsigned hz,const TwinAudioCatalog& layout)
{
    if (!hz || formats[0].alternate!=layout.formats[0].alternate ||
        formats[1].alternate!=layout.formats[1].alternate) {
        releaseInterfaces();
        if (hz) for (unsigned d=0;d<2;++d) {
            formats[d]=layout.formats[d];
            stream[d].stride=layout.count[d]*4;
            stream[d].ringChannel=nullptr;
            for (unsigned i=0;i<layout.count[d];++i)
                if (stream[d].stride!=stream[d].ringStride || layout.ringChannel[d][i]!=i) {
                    stream[d].ringChannel=layout.ringChannel[d];
                    break;
                }
            stream[d].packetCapacity=formats[d].intervalBytes;
        }
    }
    __atomic_store_n(&nominalHz,hz,__ATOMIC_RELEASE);
    IOLockUnlock(lifecycle);
}

int TwinDuplex::prepare()
{
    IOLockLock(lifecycle);
    int result = -92;
    if (!disconnected && stream[0].opened && stream[1].opened) result = 0;
    else if (!disconnected) {
        auto *siblings = control->getDevice()->getChildIterator(gIOServicePlane);
        if (siblings) {
            while (auto *object = siblings->getNextObject()) {
                auto *iface = OSDynamicCast(IOUSBHostInterface,object);
                const auto *desc = iface ? iface->getInterfaceDescriptor() : nullptr;
                if (!desc || desc->bAlternateSetting || desc->bInterfaceClass != 1 ||
                    desc->bInterfaceSubClass != 2) continue;
                for (unsigned d=0; d<2; ++d) if (!stream[d].iface &&
                    desc->bInterfaceNumber == formats[d].interfaceNumber) {
                    iface->retain();
                    stream[d].iface = iface;
                }
            }
            siblings->release();
        }
        bool ready = stream[0].iface && stream[1].iface;
        // Acquire both before changing either alternate. Never seize another owner.
        for (unsigned d=0; ready && d<2; ++d) {
            auto& s=stream[d];
            ready = s.opened = s.iface->open(client);
            const auto *desc = ready ? s.iface->getInterfaceDescriptor() : nullptr;
            ready = ready && desc && !desc->bAlternateSetting;
        }
        for (unsigned d=0; ready && d<2; ++d) {
            auto& s = stream[d];
            for (unsigned i=0; ready && i<depth; ++i) {
                auto& slot = s.slots[i];
                slot.buffer = s.iface->createIOBuffer(d == capture ? kIODirectionIn : kIODirectionOut,
                                                      packets*s.packetCapacity);
                ready = slot.buffer && slot.buffer->getBytesNoCopy();
                slot.direction=d; slot.index=i;
                slot.callback = {this,completed,&slot};
            }
        }
        if (ready) result = 0;
        else releaseInterfaces();
    }
    IOLockUnlock(lifecycle);
    return result;
}

bool TwinDuplex::releaseInterfaces()
{
    bool idle=true;
    for (int d=capture; d>=0; --d) {
        auto& s=stream[d];
        for (auto& slot : s.slots) if (slot.buffer) { slot.buffer->release(); slot.buffer=nullptr; }
        if (s.pipe) { s.pipe->release(); s.pipe=nullptr; }
        if (s.alternateSet && !s.iface->isInactive()) {
            const IOReturn status=s.iface->selectAlternateSetting(0);
            if (status) {
                IOLog("UAD USB Twin audio: deselect alternate failed, status %#x\n",status);
                idle=false;
            }
        }
        if (s.opened) s.iface->close(client);
        if (s.iface) { s.iface->release(); s.iface=nullptr; }
        s.opened = s.alternateSet = false;
    }
    return idle;
}

void TwinDuplex::completed(void *owner, void *parameter, IOReturn rc,
                           IOUSBHostIsochronousTransaction *)
{
    auto& self = *static_cast<TwinDuplex *>(owner);
    auto& slot = *static_cast<Slot *>(parameter);
    IOLockLock(self.state);
    const unsigned d=slot.direction;
    const auto& in=self.stream[capture];
    const auto& out=self.stream[playback];
    const bool badTransfer=rc && !(d==capture && rc==kIOReturnUnderrun);
    unsigned p=0;
    for (;p<packets;++p) {
        const auto& t=slot.list[p];
        const bool bad=d==capture ?
            twin_capture_frames(t.status,t.completeCount,in.packetCapacity,in.stride,out.packetCapacity,out.stride)<0 :
            t.status || t.completeCount!=t.requestCount;
        if (bad) break;
    }
    self.diagnostics->update([&](auto& s) {
        const auto tick=mach_absolute_time();
        s.complete(d,slot.index,tick);
        if (p<packets) {
            const auto& t=slot.list[p];
            s.fault(StallFault::packet,d,slot.index,tick,0,p,rc,t.status,t.requestCount,t.completeCount);
        } else if (badTransfer) {
            s.fault(StallFault::completion,d,slot.index,tick,0,noPacket,rc,0,0,0);
        }
    });
    slot.status=rc; slot.pending=false; slot.done=true;
    if (self.running) self.worker->signal();
    IOLockWakeup(self.state,&slot,false);
    IOLockUnlock(self.state);
}

bool TwinDuplex::submit(unsigned d, unsigned index, IOReturn *failure)
{
    auto& s=stream[d];
    auto& slot=s.slots[index];
    IOLockLock(state);
    slot.done=false; slot.pending=true;
    diagnostics->update([&](auto& v){ v.attempt(d,index,nextFrame[d]); });
    IOLockUnlock(state);
    auto rc=s.pipe->io(slot.buffer,slot.list,packets,nextFrame[d]++,kIsochronousTransferOptionsNone,&slot.callback);
    const auto busFrame=rc ? control->getDevice()->getFrameNumber() : 0;
    unsigned bytes=0;
    if (rc) for (const auto& transaction : slot.list) bytes+=transaction.requestCount;
    diagnostics->update([&](auto& v) {
        v.submitted(d,index,!rc);
        if (rc) v.fault(StallFault::submission,d,index,mach_absolute_time(),busFrame,noPacket,rc,0,bytes,0);
    });
    if (rc) {
        IOLog("UAD USB Twin audio: submit endpoint 0x%x slot %u USB frame %llu bytes %u first %u last %u status 0x%x\n",
              formats[d].endpoint,index,nextFrame[d]-1,bytes,slot.list[0].requestCount,
              slot.list[packets-1].requestCount,rc);
        IOLockLock(state);
        slot.pending=false;
        IOLockWakeup(state,&slot,false);
        IOLockUnlock(state);
        if (!failure) __atomic_store_n(&ioError, static_cast<unsigned>(rc), __ATOMIC_RELEASE);
    }
    if (failure) *failure=rc;
    return rc == kIOReturnSuccess;
}

int TwinDuplex::start(unsigned long long *stamp)
{
    IOLockLock(lifecycle);
    IOLockLock(state);
    const bool active=running || working;
    IOLockUnlock(state);
    if (!nominalHz || disconnected || !stream[0].opened || !stream[1].opened || active || error()) {
        IOLockUnlock(lifecycle); return -116;
    }
    // Windows programs the UAC2 frequency at each physical stream start,
    // then selects the OUT and IN alternates (uausbaudio.sys 0x14004ae00).
    int clockResult=twin_set_stream_frequency(UsbTwinAudio::control,control,streamClockIndex,nominalHz);
    if (clockResult) {
        IOLog("UAD USB Twin audio: UAC2 stream clock %#x at %u Hz failed (%d)\n",
              streamClockIndex,nominalHz,clockResult);
        releaseInterfaces();
        IOLockUnlock(lifecycle); return clockResult;
    }
    for (unsigned d=playback; d<=capture; ++d) {
        auto& s=stream[d];
        s.alternateSet=!s.iface->selectAlternateSetting(formats[d].alternate);
        if (s.alternateSet) s.pipe=s.iface->copyPipe(formats[d].endpoint);
        const auto *ep=s.pipe ? s.pipe->getEndpointDescriptor() : nullptr;
        if (!ep || ep->bEndpointAddress!=formats[d].endpoint ||
            ep->bmAttributes!=(d==capture ? 0x25 : 5) || ep->bInterval!=1) {
            IOLog("UAD USB Twin audio: interface %u alternate %u endpoint %#x unavailable\n",
                  formats[d].interfaceNumber,formats[d].alternate,formats[d].endpoint);
            releaseInterfaces();
            IOLockUnlock(lifecycle); return -92;
        }
    }
    captureFrames = head = emptyBatches = silentRefills = 0;
    captureOnlySlot=depth;
    __atomic_store_n(&samplePosition,0u,__ATOMIC_RELEASE);
    for (auto& s:stream) s.cursor=0;
    bool ok=true;
    AbsoluteTime observed{};
    auto frame=control->getDevice()->getFrameNumber(&observed);
    if (!frame || !observed) { releaseInterfaces(); IOLockUnlock(lifecycle); return -92; }
    diagnostics->update([&](auto& s){ s.begin(nominalHz); });
    const auto firstFrame=frame+twin_frame_lead;
    nextFrame[capture]=firstFrame;
    for (unsigned i=0; ok && i<depth; ++i) {
        for (unsigned d=0; d<2; ++d) {
            auto& s=stream[d];
            auto& slot=s.slots[i];
            __builtin_memset(slot.buffer->getBytesNoCopy(),0,packets*s.packetCapacity);
            for (unsigned p=0; p<packets; ++p) {
                slot.list[p]={};
                slot.list[p].offset=p*s.packetCapacity;
                slot.list[p].requestCount=(d==capture) ? s.packetCapacity : 0;
            }
        }
        ok=submit(capture,i);
    }
    // Windows uausbaudio starts the input group, waits for readiness, then
    // joins the output group to the same timeline (0x14004e850/0x14004eb60).
    // Each new OUT transfer uses feedback from EP83 for the corresponding
    // future IN slot. No ring data or UA clock position is consumed in priming.
    uint64_t deadline=0, initialTime=0;
    clock_interval_to_deadline(1800,kMillisecondScale,&deadline);
    unsigned long long firstPair=0;
    unsigned elapsedBatches=0;
    int waitingOn=-1;
    auto& in=stream[capture];
    auto& out=stream[playback];
    while (ok) {
        auto currentFrame=firstFrame+elapsedBatches;
        bool paired=firstPair && currentFrame>=firstPair;
        for (unsigned d=paired ? playback : capture; ok && d<=capture; ++d) {
            auto& slot=stream[d].slots[head];
            IOLockLock(state);
            while (!slot.done && ok) {
                if (IOLockSleepDeadline(state,&slot,deadline,THREAD_UNINT)==THREAD_TIMED_OUT && !slot.done) {
                    waitingOn=formats[d].endpoint;
                    ok=false;
                }
            }
            IOLockUnlock(state);
        }
        if (!ok) break;
        const auto& rx=in.slots[head];
        if (rx.status && rx.status!=kIOReturnUnderrun) { ok=false; break; }
        unsigned sizes[packets], firstSample=packets;
        bool full=true;
        for (unsigned p=0; p<packets; ++p) {
            const auto& r=rx.list[p];
            int frames=twin_capture_frames(r.status,r.completeCount,in.packetCapacity,in.stride,
                                           out.packetCapacity,out.stride);
            if (frames<0) { ok=false; break; }
            sizes[p]=static_cast<unsigned>(frames)*out.stride;
            if (!frames) full=false;
            else if (firstSample==packets) firstSample=p;
        }
        if (!ok) break;
        if (paired) {
            if (!validPair(head)) { ok=false; break; }
            if (firstSample<packets) {
                uint64_t offset=0;
                nanoseconds_to_absolutetime(((currentFrame-frame)*packets+firstSample)*125000ULL,&offset);
                initialTime=observed+offset;
                break;
            }
        }
        if (mach_absolute_time()>=deadline) { ok=false; break; }
        if (!firstPair && full) {
            firstPair=nextFrame[capture];
            nextFrame[playback]=firstPair;
            clock_interval_to_deadline(1000,kMillisecondScale,&deadline);
        }
        if (firstPair) {
            auto& tx=out.slots[head];
            for (unsigned p=0;p<packets;++p)
                tx.list[p].requestCount=firstSample==packets ?
                    twin_initial_frames(nominalHz,(nextFrame[playback]%1000)*packets+p)*out.stride : sizes[p];
        }
        ok=submit(capture,head) && (!firstPair || submit(playback,head));
        head=(head+1)%depth;
        diagnostics->update([&](auto& s){ s.live.head=head; });
        ++elapsedBatches;
    }
    IOLockLock(state);
    running=ok;
    diagnostics->update([&](auto& s) {
        s.live.phase=static_cast<uint64_t>(ok ? StallPhase::playing : StallPhase::failed);
        if (waitingOn>=0) s.fault(StallFault::startTimeout,waitingOn==formats[capture].endpoint ? capture : playback,
                                  head,mach_absolute_time(),0,noPacket,kIOReturnTimeout,0,0,0);
    });
    if (ok) worker->signal();
    IOLockUnlock(state);
    if (!ok) {
        IOLog("UAD USB Twin audio: startup failed at %u Hz, elapsed batches %u, first paired frame %llu, waiting endpoint %d, USB error 0x%x\n",
              nominalHz,elapsedBatches,firstPair,waitingOn,error());
        stopLocked();
    }
    else {
        IOLog("UAD USB Twin audio: %u Hz input ready in batch %llu, duplex in batch %u\n",
              nominalHz,firstPair-firstFrame-depth,elapsedBatches);
        if (stamp) *stamp=initialTime;
    }
    IOLockUnlock(lifecycle);
    return ok ? 0 : -92;
}

bool TwinDuplex::validPair(unsigned i,bool captureOnly) const
{
    auto& in=stream[capture]; auto& out=stream[playback];
    auto& rx=in.slots[i]; auto& tx=out.slots[i];
    if ((rx.status && rx.status != kIOReturnUnderrun) || (!captureOnly && tx.status)) {
        IOLog("UAD USB Twin audio: slot %u capture completion 0x%x playback 0x%x\n",i,rx.status,tx.status);
        return false;
    }
    for (unsigned p=0; p<packets; ++p) {
        const auto& r=rx.list[p]; const auto& t=tx.list[p];
        if ((!captureOnly && (t.status || t.completeCount != t.requestCount)) ||
            twin_capture_frames(r.status,r.completeCount,in.packetCapacity,in.stride,
                                out.packetCapacity,out.stride) < 0) {
            IOLog("UAD USB Twin audio: slot %u packet %u capture 0x%x %u/%u playback 0x%x %u/%u\n",
                  i,p,r.status,r.completeCount,r.requestCount,t.status,t.completeCount,t.requestCount);
            return false;
        }
    }
    return true;
}

void TwinDuplex::recordLateDecision(uint64_t refused,uint64_t before,uint64_t after,uint64_t selected,bool drained)
{
    diagnostics->update([&](auto& s) {
        s.recovery={s.live.epoch,refused,before,after,selected,drained,silentRefills};
    });
}

#include "twin_duplex_pair.inc"

bool TwinDuplex::retire(unsigned i)
{
    if (!validPair(i,i==captureOnlySlot)) return false;
    auto& in=stream[capture]; auto& out=stream[playback];
    auto& rx=in.slots[i]; auto& tx=out.slots[i];
    unsigned batchBytes=0;
    for (const auto& packet:rx.list) batchBytes+=packet.completeCount;
    bool priming=!batchBytes && !captureFrames;
    unsigned long long previous=captureFrames;
    for (unsigned p=0; p<packets; ++p) {
        auto& r=rx.list[p]; auto& t=tx.list[p];
        unsigned frames=r.completeCount/in.stride;
        auto *input=static_cast<unsigned char *>(rx.buffer->getBytesNoCopy())+r.offset;
        auto *output=static_cast<unsigned char *>(tx.buffer->getBytesNoCopy())+t.offset;
        twin_route_samples(true,in.samples,in.cursor,ring,input,frames,in.stride,in.ringStride,in.ringChannel);
        in.cursor=(in.cursor+frames)%ring;
        captureFrames+=frames;
        // EP83 is the implicit feedback endpoint for EP03. Mirror the actual
        // complete-frame count. A wholly empty startup batch is rejected by
        // the Mac USB stack on OUT. Prime it with zeroed nominal-rate PCM.
        if (!batchBytes) {
            unsigned seed=twin_initial_frames(nominalHz,(nextFrame[playback]%1000)*packets+p);
            __builtin_memset(output,0,seed*out.stride);
            t.requestCount=seed*out.stride;
            continue;
        }
        twin_route_samples(false,out.samples,out.cursor,ring,output,frames,out.stride,out.ringStride,out.ringChannel);
        out.cursor=(out.cursor+frames)%ring;
        t.requestCount=frames*out.stride;
    }
    // Empty intervals can occur while starting. A non-advancing stream must
    // eventually fail instead of reporting an indefinitely frozen clock.
    emptyBatches = (previous==captureFrames) ? emptyBatches+1 : 0;
    if (!priming && emptyBatches>=32) {
        diagnostics->update([&](auto& s) {
            s.fault(StallFault::emptyCapture,capture,i,mach_absolute_time(),0,noPacket,kIOReturnNotResponding,0,0,0);
        });
        __atomic_store_n(&ioError,static_cast<unsigned>(kIOReturnNotResponding),__ATOMIC_RELEASE);
        return false;
    }
    __atomic_store_n(&samplePosition,in.cursor,__ATOMIC_RELEASE);
    diagnostics->update([&](auto& s) {
        ++s.live.pairsProcessed; s.live.lastPairFrame=s.live.pipe[capture].frame[i];
        s.live.lastPairSlot=i; s.live.samples=captureFrames;
        if (previous/ring!=captureFrames/ring) ++s.live.wrapDue;
    });
    if (!submitPair(i)) return false;
    IOLockLock(state);
    const auto cb=callback; void *ctx=cookie;
    bool endOfRing=previous/ring != captureFrames/ring;
    bool timer=timerEnabled && period && previous/period != captureFrames/period;
    inCallback=cb && (endOfRing || timer);
    IOLockUnlock(state);
    auto dispatch=[&](StallCallback kind,unsigned event) {
        diagnostics->update([&](auto& s){ s.callback(kind,event,true,mach_absolute_time()); });
        cb(extension,event,0,ctx);
        diagnostics->update([&](auto& s){ s.callback(kind,event,false,mach_absolute_time()); });
    };
    if (cb && endOfRing) dispatch(StallCallback::wrap,0x6c);
    if (cb && timer) dispatch(StallCallback::period,0x6d);
    IOLockLock(state);
    inCallback=false;
    IOLockWakeup(state,&inCallback,false);
    IOLockUnlock(state);
    return true;
}

void TwinDuplex::setNotifications(AudioCallback cb,void *ctx)
{
    IOLockLock(state);
    notification=cb;
    notificationContext=ctx;
    if (cb && !interruptStopped) worker->signal();
    IOLockUnlock(state);
}

void TwinDuplex::notificationCompleted(void *owner,void *,IOReturn rc,uint32_t bytes)
{
    auto& self=*static_cast<TwinDuplex *>(owner);
    IOLockLock(self.state);
    self.interruptPending=false;
    self.interruptReady=true;
    self.interruptStatus=rc;
    self.interruptBytes=bytes;
    if (!self.interruptStopped) self.worker->signal();
    IOLockWakeup(self.state,&self.interruptPending,false);
    IOLockUnlock(self.state);
}

// Only the audio work loop submits reads or dispatches UA notifications.
// The completion merely transfers ownership of the one buffer back to it.
void TwinDuplex::serviceNotification()
{
    IOLockLock(state);
    if (interruptStopped || interruptPending || !notification) { IOLockUnlock(state); return; }
    const auto cb=notification;
    void *context=notificationContext;
    bool ready=interruptReady;
    interruptReady=false;
    IOReturn rc=interruptStatus;
    uint32_t bytes=interruptBytes;
    IOLockUnlock(state);
    unsigned event=0,arg=0;
    if (ready && !rc && twin_audio_event(interruptBuffer->getBytesNoCopy(),bytes,&event,&arg)) {
        client->setProperty("UADUSBLastAudioEvent",event,32);
        client->setProperty("UADUSBAudioEventCount",++eventCount,32);
        diagnostics->update([&](auto& s){ s.callback(StallCallback::notification,event,true,mach_absolute_time()); });
        cb(extension,event,arg,context);
        diagnostics->update([&](auto& s){ s.callback(StallCallback::notification,event,false,mach_absolute_time()); });
    }
    IOLockLock(state);
    bool arm=!rc && notification && !interruptStopped;
    interruptPending=arm;
    IOLockUnlock(state);
    if (arm) rc=interruptPipe->io(interruptBuffer,32,&interruptCompletion,0);
    if (rc) {
        IOLockLock(state);
        interruptStopped=true;
        interruptPending=false;
        IOLockUnlock(state);
        client->setProperty("UADUSBInterruptStatus",static_cast<uint32_t>(rc),32);
    }
}

void TwinDuplex::work()
{
    diagnostics->update([](auto& s){ ++s.live.workerVisits; s.live.lastWorkerTick=mach_absolute_time(); });
    serviceNotification();
    IOLockLock(state);
    while (running && readyToRetire(head)) {
        working=true;
        IOLockUnlock(state);
        bool ok=retire(head);
        IOLockLock(state);
        if (!ok) {
            if (!error()) __atomic_store_n(&ioError,static_cast<unsigned>(kIOReturnIOError),__ATOMIC_RELEASE);
            diagnostics->update([&](auto& s) {
                s.live.phase=static_cast<uint64_t>(StallPhase::failed); s.live.terminalStatus=error();
            });
            running=false;
        }
        head=(head+1)%depth;
        diagnostics->update([&](auto& s){ s.live.head=head; });
        working=false;
        IOLockWakeup(state,&working,false);
    }
    IOLockUnlock(state);
}

void TwinDuplex::stopLocked()
{
    IOLockLock(state);
    diagnostics->update([](auto& s){ s.drain(); });
    running=false;
    if (lateWaitSlot) IOLockWakeup(state,lateWaitSlot,false);
    while (working) IOLockSleep(state,&working,THREAD_UNINT);
    IOLockUnlock(state);
    for (auto& s:stream) if (s.pipe) s.pipe->abort(IOUSBHostIOSource::kAbortSynchronous);
    IOLockLock(state);
    for (auto& s:stream) for (auto& slot:s.slots) {
        while (slot.pending) IOLockSleep(state,&slot,THREAD_UNINT);
        slot.done=false;
    }
    IOLockUnlock(state);
    releaseInterfaces();
    diagnostics->update([](auto& s){ s.live.phase=static_cast<uint64_t>(StallPhase::idle); });
}
int TwinDuplex::stop(unsigned long long *stamp)
{
    IOLockLock(lifecycle);
    stopLocked();
    if (stamp) *stamp=CUAOS::AudioTime();
    __atomic_store_n(&ioError,0u,__ATOMIC_RELEASE);
    IOLockUnlock(lifecycle);
    return 0;
}
void TwinDuplex::disconnect()
{
    if (!lifecycle || !state) return;
    // Synchronize with work-loop submission before aborting the outstanding
    // interrupt. Completion does not acquire the work-loop gate.
    if (loop && installed) {
        bool pending=worker->stopNotifications();
        if (pending) interruptPipe->abort(IOUSBHostIOSource::kAbortSynchronous);
        IOLockLock(state);
        while (interruptPending) IOLockSleep(state,&interruptPending,THREAD_UNINT);
        IOLockUnlock(state);
    }
    IOLockLock(lifecycle);
    disconnected=true;
    stopLocked();
    IOLockUnlock(lifecycle);
}
void TwinDuplex::setCallback(AudioCallback cb, void *ctx)
{
    IOLockLock(state);
    while (inCallback) IOLockSleep(state,&inCallback,THREAD_UNINT);
    callback=cb; cookie=ctx;
    IOLockUnlock(state);
}
void TwinDuplex::setPeriod(unsigned frames,bool enabled)
{
    IOLockLock(state); period=frames; timerEnabled=enabled; IOLockUnlock(state);
}
void TwinDuplex::enablePeriod()
{
    IOLockLock(state); timerEnabled=true; IOLockUnlock(state);
}
TwinDuplex::~TwinDuplex()
{
    disconnect();
    if (installed) loop->removeEventSource(worker);
    if (interruptBuffer) interruptBuffer->release();
    if (interruptPipe) interruptPipe->release();
    if (worker) worker->release();
    if (diagnostics) diagnostics->release();
    if (loop) loop->release();
    for (auto& s:stream) if (s.native) s.native->RemoveRef();
    if (state) IOLockFree(state);
    if (lifecycle) IOLockFree(lifecycle);
}
