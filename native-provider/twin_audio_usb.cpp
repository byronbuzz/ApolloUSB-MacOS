#include "twin_audio_usb.hpp"
#include "twin_packets.h"
#include <IOKit/usb/USB.h>
#include <kern/clock.h>

int UsbTwinAudio::control(void *ctx,uint8_t type,uint8_t command,uint16_t value,
                          uint16_t index,void *buffer,unsigned size)
{
    if (!ctx || size>0xffff) return -28;
    StandardUSB::DeviceRequest request{};
    request.bmRequestType=type; request.bRequest=command;
    request.wValue=value; request.wIndex=index; request.wLength=static_cast<uint16_t>(size);
    uint32_t actual=0;
    const bool clockWrite = type == 0x41 && (command == 5 || command == 7) && !size;
    auto *interface=static_cast<IOUSBHostInterface *>(ctx);
    auto rc=interface->deviceRequest(request,buffer,actual,clockWrite ? 3000 : 500);
    // Request 0x10 returns the current 40-word mixer snapshot. A zero-byte
    // timeout contains no lock indication. Read it once more with a short
    // deadline. The caller still validates both checksum words on success.
    if (type==0xc1 && command==0x10 && value==0 && index==0 &&
        size==sizeof(TwinMixerSnapshot) && buffer && actual==0 &&
        (rc==kIOReturnTimeout || rc==kIOUSBTransactionTimeout)) {
        rc=interface->deviceRequest(request,buffer,actual,100);
        IOLog("UAD USB Twin mixer snapshot after timeout: status %#x bytes %u\n",rc,actual);
    }
    if ((type==0x21 || type==0xa1) && command==1 && value==0x0100 && size==4 && buffer) {
        uint32_t hz=0;
        if (type==0x21 || (!rc && actual==sizeof(hz))) __builtin_memcpy(&hz,buffer,sizeof(hz));
        IOLog("UAD USB Twin stream clock: %s index %#x Hz %u status %#x bytes %u\n",
              type==0x21 ? "SET_CUR" : "GET_CUR",index,hz,rc,actual);
    } else if (clockWrite || rc)
        IOLog("UAD USB Twin control: type %#x request %u value %u status %#x bytes %u\n",type,command,value,rc,actual);
    if (clockWrite && command == 5 && (rc == kIOReturnTimeout || rc == kIOUSBTransactionTimeout))
        return twinRateWriteTimedOut;
    return rc ? -92 : static_cast<int>(actual);
}

int UsbTwinAudio::initialize(IOService& client,IOUSBHostInterface& usb)
{
    gate=IOLockAlloc();
    statusGate=IOLockAlloc();
    clockLoop=IOWorkLoop::workLoop();
    clockTimer=IOTimerEventSource::timerEventSource(kIOTimerEventSourceOptionsPriorityWorkLoop,
                                                   &client,sampleClock);
    if (!gate || !statusGate || !clockLoop || !clockTimer) return -1;
    clockTimer->setRefcon(this);
    timerInstalled=clockLoop->addEventSource(clockTimer)==kIOReturnSuccess;
    if (!timerInstalled) return -1;
    service=&client;
    const auto *cfg=usb.getConfigurationDescriptor();
    if (!cfg) return -92;
    client.setProperty("UADUSBAudioInitStep","USB descriptors and clock status");
    int result=catalog.read(control,&usb,reinterpret_cast<const uint8_t *>(cfg),
                            cfg->wTotalLength,parent.Hwid(),2);
    if (result) return result;
    // Cache the device's immutable alternate descriptions before publication.
    // A failed high-rate descriptor must not hide the base-rate device.
    if (!catalog.mapRingChannels(catalog)) return -28;
    for (unsigned i=0;i<2;++i) {
        auto& layout=fasterLayouts[i];
        if (layout.read(control,&usb,reinterpret_cast<const uint8_t *>(cfg),
                        cfg->wTotalLength,parent.Hwid(),(i+2)*2) || !layout.mapRingChannels(catalog))
            layout.hwid=0;
    }
    client.setProperty("UADUSBAudioInitialRateCode",catalog.rate,32);
    client.setProperty("UADUSBAudioInitStep","Internal clock and 48 kHz readback");
    result=catalog.selectInternal48k(control,&usb,[](){ IOSleep(50); });
    client.setProperty("UADUSBClockInitStatus",static_cast<uint32_t>(result),32);
    if (result && result!=-92) return result;
    if (!result) source=12;
    // UA retains the audio extension at AddDevice. Allocate the channel rings
    // even after a transient clock failure so SetSampleClock can recover it.
    client.setProperty("UADUSBAudioInitStep","UA audio buffers");
    result=duplex.initialize(client,usb,*this,catalog);
    if (!result) {
        IOLockLock(gate);
        iface=&usb;
        refreshClockLocked(); // Seed the inventory before AddDevice can query it.
        IOLockUnlock(gate);
        client.setProperty("UADUSBAudioInitStep",source==12 ? "Audio extension ready" : "Awaiting sample clock");
    }
    return result;
}

bool UsbTwinAudio::rateMatches()
{
    unsigned code,hz;
    return iface && source!=~0u && !catalog.readClockStatus(control,iface,code,hz) &&
           code==catalog.rate && twin_valid_frequency(code,hz);
}

// All USB control operations here run on the clock callout or before
// registration. The stock manager can read the published record while a
// control transfer (including the firmware snapshot retry) is outstanding.
void UsbTwinAudio::publishClockLocked(int result,unsigned code,unsigned lock,uint64_t validUntil)
{
    TwinPublishedInfo next{};
    next.status=TwinAudioExtension::GetAudioDeviceInfo(&next.info);
    if (!next.status) next.status=result;
    next.info.supportedRates=(1u<<1)|(1u<<2);
    if (fasterLayouts[0].hwid) next.info.supportedRates|=(1u<<3)|(1u<<4);
    if (fasterLayouts[1].hwid) next.info.supportedRates|=(1u<<5)|(1u<<6);
    next.info.rate=twin_nominal_hz(code) ? code : 0;
    next.info.lockState=lock;
    next.validUntil=validUntil;
    UAD2AudioTransportInfo rings{};
    duplex.info(&rings);
    next.info.latencies[1]=rings.outputLatency;
    IOLockLock(statusGate);
    published=next;
    publishedRings=rings;
    configuredRate=catalog.rate;
    IOLockUnlock(statusGate);
}

void UsbTwinAudio::refreshClockLocked()
{
    constexpr unsigned pollMs=500;
    uint64_t begin,afterRate,end,validUntil;
    clock_get_uptime(&begin);
    clock_interval_to_deadline(2*pollMs,kMillisecondScale,&validUntil);
    unsigned code=0,hz=0,lock=2;
    int result=catalog.readClockStatus(control,iface,code,hz);
    clock_get_uptime(&afterRate);
    TwinMixerSnapshot mixer{};
    if (!result && !mixer.read(control,iface)) {
        const unsigned observed=mixer.lockState();
        if (observed==1 || (source!=~0u && code==catalog.rate && twin_valid_frequency(code,hz)))
            lock=observed;
    }
    clock_get_uptime(&end);
    publishClockLocked(result,code,lock,validUntil);
    uint64_t totalNs;
    absolutetime_to_nanoseconds(end-begin,&totalNs);
    if (totalNs>=100000000) {
        uint64_t rateNs,snapshotNs;
        absolutetime_to_nanoseconds(afterRate-begin,&rateNs);
        absolutetime_to_nanoseconds(end-afterRate,&snapshotNs);
        service->setProperty("UADUSBSlowClockReadUS",rateNs/1000,64);
        service->setProperty("UADUSBSlowMixerReadUS",snapshotNs/1000,64);
    }
    clockTimer->setTimeoutMS(pollMs);
}

void UsbTwinAudio::sampleClock(OSObject *,IOTimerEventSource *timer)
{
    auto& self=*static_cast<UsbTwinAudio *>(timer->getRefcon());
    IOLockLock(self.gate);
    if (self.iface) self.refreshClockLocked();
    IOLockUnlock(self.gate);
}

int UsbTwinAudio::GetAudioDeviceInfo(UAD2AudioDeviceInfo *out)
{
    uint64_t now;
    IOLockLock(statusGate);
    clock_get_uptime(&now);
    int result=published.read(now,out);
    IOLockUnlock(statusGate);
    return result;
}
unsigned UsbTwinAudio::GetFirmwareRate()
{
    IOLockLock(statusGate);
    unsigned rate=configuredRate;
    IOLockUnlock(statusGate);
    return rate;
}
int UsbTwinAudio::GetTransportInfo(UAD2AudioTransportInfo *out)
{
    if (!out) return -28;
    IOLockLock(statusGate);
    *out=publishedRings;
    IOLockUnlock(statusGate);
    return 0;
}
int UsbTwinAudio::StartTransport(unsigned long long *time)
{
    // A rate change can replace the alternates after the last PrepareTransport.
    int result=PrepareTransport();
    return result ? result : duplex.start(time);
}
int UsbTwinAudio::PrepareTransport()
{
    IOLockLock(gate);
    bool ready=iface && rateMatches();
    IOLockUnlock(gate);
    return ready ? duplex.prepare() : -92;
}
int UsbTwinAudio::SetSampleClock(UAD2ClockSource requested,UAD2SampleRate rate,int force)
{
    if (!twin_nominal_hz(rate)) return -10;
    IOLockLock(gate);
    if (!iface) { IOLockUnlock(gate); return -92; }
    bool known=false;
    for (unsigned i=0;i<catalog.clockCount;++i) if (catalog.clocks[i].code==requested) known=true;
    if (!known) { IOLockUnlock(gate); return -10; }
    unsigned previousRate=catalog.rate,previousSource=source;
    if (!force && requested==source && rate==catalog.rate && rateMatches()) {
        IOLockUnlock(gate);
        return 0;
    }
    auto *layout=rate<=2 ? &catalog : &fasterLayouts[(rate-3)/2];
    if (!layout->hwid) { IOLockUnlock(gate); return -10; }
    if (!duplex.beginClockChange()) { IOLockUnlock(gate); return -116; }
    // Lock belongs to the old configuration until the hardware transition finishes.
    publishClockLocked(0,catalog.rate,2,0);
    bool pending=source==~0u;
    int result=catalog.configureClock(control,iface,[](){ IOSleep(50); },rate,requested,
                    force || pending || previousRate!=rate,force || pending || previousSource!=requested);
    source=result ? ~0u : static_cast<unsigned>(requested);
    // A valid EP0 frequency precedes PCM readiness on this FX3. Keep both
    // streaming interfaces idle across the settling window. At the far end
    // recheck the actual frequency and, on Internal, the physical lock bit.
    if (!result) {
        IOSleep(750);
        TwinMixerSnapshot physical{};
        const bool frequencyReady=rateMatches();
        const int snapshot=requested==12 ? physical.read(control,iface) : 0;
        if (!frequencyReady || snapshot || (requested==12 && physical.lockState()!=0)) {
            IOLog("UAD USB Twin audio: clock %u rate %u after settling, frequency valid %d mixer %d lock %u\n",
                  requested,rate,frequencyReady,snapshot,physical.lockState());
            result=-92;
            source=~0u;
        }
    }
    duplex.finishClockChange(result ? 0 : twin_nominal_hz(rate),*layout);
    publishClockLocked(result,catalog.rate,2,0);
    auto cb=notify;
    void *ctx=cookie;
    IOLockUnlock(gate);
    if (!result && cb && previousRate!=rate) cb(this,0x67,rate,ctx);
    if (!result && cb && previousSource!=requested) cb(this,0x68,requested,ctx);
    return result;
}
void UsbTwinAudio::SetNotificationCallback(AudioCallback cb,void *ctx)
{
    IOLockLock(gate);
    notify=cb; cookie=ctx;
    duplex.setNotifications(cb,ctx);
    IOLockUnlock(gate);
}
int UsbTwinAudio::SetPeriodicTimerIntervalInFrames(unsigned value,int enabled)
{
    if (value>=8192) return -28;
    duplex.setPeriod(value+1,enabled!=0);
    return 0;
}
void UsbTwinAudio::disconnect()
{
    if (gate) {
        IOLockLock(gate); iface=nullptr; notify=nullptr; cookie=nullptr; IOLockUnlock(gate);
    }
    // The worker tests iface and rearms under gate. After clearing iface,
    // cancel the delayed call and wait outside both locks before releasing USB.
    if (timerInstalled) clockTimer->cancelTimeout();
    if (statusGate) {
        IOLockLock(statusGate);
        published.status=-92;
        published.validUntil=0;
        IOLockUnlock(statusGate);
    }
    duplex.disconnect();
}
UsbTwinAudio::~UsbTwinAudio()
{
    disconnect();
    if (timerInstalled) clockLoop->removeEventSource(clockTimer);
    if (clockTimer) clockTimer->release();
    if (clockLoop) clockLoop->release();
    if (statusGate) IOLockFree(statusGate);
    if (gate) IOLockFree(gate);
}
