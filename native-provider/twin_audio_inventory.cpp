// Compare native inventory with physical EP0 replies. --check-startup explicitly selects the Twin clock.
#include <CoreFoundation/CoreFoundation.h>
#include "twin_audio.hpp"
#include "twin_packets.h"
extern "C" {
#include "usb_registry.h"
}
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int transferControl(void *ctx, uint8_t type, uint8_t command, uint16_t value,
                       uint16_t index, void *buffer, unsigned size)
{
    auto usb = static_cast<IOUSBDeviceInterface500 **>(ctx);
    IOUSBDevRequestTO req{};
    req.bmRequestType = type;
    req.bRequest = command;
    req.wValue = value;
    req.wIndex = index;
    req.wLength = static_cast<uint16_t>(size);
    req.pData = buffer;
    bool clockWrite = type == 0x41 && (command == 5 || command == 7) && !size;
    req.completionTimeout = req.noDataTimeout = clockWrite ? 3000 : 500;
    auto rc = (*usb)->DeviceRequestTO(usb, &req);
    if (rc || req.wLenDone != size)
        fprintf(stderr,"USB request %#x/%u status %#x bytes %u/%u\n",
                type,command,rc,(unsigned)req.wLenDone,size);
    if (clockWrite) printf("Twin clock request %u value %u returned %#x\n",command,value,rc);
    if (clockWrite && command == 5 && (rc == kIOReturnTimeout || rc == kIOUSBTransactionTimeout))
        return twinRateWriteTimedOut;
    return rc ? -1 : static_cast<int>(req.wLenDone);
}

static int checkNativeMixer(io_connect_t connection,uint64_t hwid,const TwinMixerSnapshot *physical)
{
    struct { uint64_t hwid; uint32_t count, offset; } request{hwid,40,0};
    struct { int32_t status; TwinMixerSnapshot snapshot; } mixer{};
    size_t bytes=sizeof(mixer);
    auto rc=IOConnectCallStructMethod(connection,136,&request,sizeof(request),&mixer,&bytes);
    printf("Native selector 136 kernel %#x, UA status %d, reply %zu bytes\n", rc,mixer.status,bytes);
    if (rc || bytes!=sizeof(mixer) || mixer.status) return 1;
    unsigned check=0;
    for (unsigned i=0;i<38;++i) check^=mixer.snapshot.words[i];
    if (mixer.snapshot.words[38]!=check || mixer.snapshot.words[39]!=~check) return 1;
    printf("Native mixer checksum valid, monitor raw %u, headphone raw %u, mute %u, lock %u\n",
           mixer.snapshot.words[2]&255,(mixer.snapshot.words[2]>>8)&255,
           (mixer.snapshot.words[2]>>16)&1,mixer.snapshot.lockState());
    printf("Native monitor/cue setting word 2: %08x\n",mixer.snapshot.words[2]);
    if (physical && (((physical->words[2]^mixer.snapshot.words[2])&0x1ffffu) ||
                     physical->lockState()!=mixer.snapshot.lockState())) {
        fputs("Native and physical monitor controls or clock lock differ between reads\n",stderr);
        return 1;
    }
    return 0;
}

// Exercise the stock mixer setter and verify both legs through independent EP0
// readback. Use only the low byte of setting 2 (CR monitor attenuation).
static int verifyMonitor(io_connect_t connection,uint64_t hwid,void *usb)
{
    TwinMixerSnapshot initial{};
    if (initial.read(transferControl,usb) || checkNativeMixer(connection,hwid,&initial)) return 1;
    const unsigned level=initial.words[2]&255;
    if (!level || level>192) return 1;
    auto setLevel=[&](unsigned value) {
        struct { uint64_t hwid; uint32_t type,channel,param,value; } cmd{hwid,2,0,1,value};
        int32_t status=-1;
        size_t bytes=sizeof(status);
        auto rc=IOConnectCallStructMethod(connection,131,&cmd,sizeof(cmd),&status,&bytes);
        printf("Native selector 131 monitor %u: kernel %#x, UA %d\n",value,rc,status);
        return !rc && bytes==sizeof(status) && !status;
    };
    auto confirm=[&](unsigned value) {
        for (unsigned i=0;i<25;++i) {
            TwinMixerSnapshot now{};
            if (now.read(transferControl,usb)) return false;
            if (now.words[2]==((initial.words[2]&~255u)|value))
                return !checkNativeMixer(connection,hwid,&now);
            usleep(20000);
        }
        return false;
    };
    bool accepted=setLevel(level-1);
    bool changed=accepted && confirm(level-1);
    bool restored=setLevel(level) && confirm(level);
    printf("Physical monitor %u -> %u -> %u, change %s, restoration %s\n",level,level-1,level,
           changed ? "verified":"unverified",restored ? "verified":"unverified");
    return !(changed && restored);
}

static int compareNative(io_connect_t connection, const TwinAudioCatalog& physical,uint64_t hwid,
                         const TwinMixerSnapshot *snapshot,void *monitorUsb,bool recover,unsigned nativeRate)
{
    char name[40]="Twin native audio verification";
    uint32_t status=~0u;
    size_t bytes=sizeof(status);
    if (IOConnectCallScalarMethod(connection,0,nullptr,0,nullptr,nullptr) ||
        IOConnectCallStructMethod(connection,142,name,sizeof(name),&status,&bytes) ||
        bytes!=sizeof(status) || status) return 1;
    if (nativeRate) {
        int32_t result=-1;
        bytes=sizeof(result);
        auto rc=IOConnectCallStructMethod(connection,161,&nativeRate,sizeof(nativeRate),&result,&bytes);
        printf("Native rate request %u Hz: kernel %#x UA %d bytes %zu\n",
               twin_nominal_hz(nativeRate),rc,result,bytes);
        return rc || bytes!=sizeof(result) || result;
    }
    if (recover) {
        // Stock SetAudioClock(source,mode), called only in an explicit maintenance check.
        const uint32_t clock[]={12,0};
        int32_t result=-1;
        bytes=sizeof(result);
        auto rc=IOConnectCallStructMethod(connection,163,clock,sizeof(clock),&result,&bytes);
        printf("Native Internal clock selection: kernel %#x UA %d bytes %zu\n",rc,result,bytes);
        return rc || bytes!=sizeof(result) || result;
    }
    if (monitorUsb) return verifyMonitor(connection,hwid,monitorUsb);
    int mixerFailed=checkNativeMixer(connection,hwid,snapshot);
    bytes=sizeof(status);
    if (IOConnectCallStructMethod(connection,158,nullptr,0,&status,&bytes) ||
        bytes!=sizeof(status) || status) {
        fprintf(stderr,"Selector 158 UA status %d\n",static_cast<int32_t>(status)); return 1;
    }
    if (!physical.hwid) return 1;
    struct { int32_t status; uint32_t pad; UAD2AudioDeviceInfo device; } info{};
    bytes=sizeof(info);
    auto rc=IOConnectCallStructMethod(connection,158,nullptr,0,&info,&bytes);
    printf("Native selector 158 kernel %#x, UA %d, bytes %zu, units %u, rate %u, clocks %u, channels %u/%u\n",
           rc,info.status,bytes,info.device.units,info.device.rate,info.device.clocks,info.device.inputs,info.device.outputs);
    if (rc || bytes!=sizeof(info) || info.status) return 1;
    printf("Native selector 158 supported rate mask %#x, source %u, lock %u\n",
           info.device.supportedRates,info.device.source,info.device.lockState);
    // With S/PDIF selected, UA removes the eight ADAT inputs from its native
    // list. The USB base alternate still describes their ring slots.
    const bool omitAdat=physical.count[capture]==22 && info.device.inputs==14;
    const bool omitSpdif=physical.count[capture]==22 && info.device.inputs==20;
    bool mismatch=info.device.units!=1 || info.device.members[0]!=physical.hwid ||
        info.device.rate!=physical.rate || info.device.clocks!=physical.clockCount ||
        (!omitAdat && !omitSpdif && info.device.inputs!=physical.count[capture]) ||
        info.device.outputs!=physical.count[playback];
    // The SDK uses a common, aligned 176-byte response for selectors 159/160.
    // Inspect only the status and documented record.
    struct Reply { int32_t status; uint32_t pad; uint8_t body[168]; } reply{};
    for (unsigned i=0;i<physical.clockCount;++i) {
        bytes=sizeof(reply);
        UAD2ClockSourceInfo clock{};
        reply={};
        rc=IOConnectCallStructMethod(connection,159,&i,sizeof(i),&reply,&bytes);
        memcpy(&clock,reply.body,sizeof(clock));
        if (rc || bytes!=sizeof(reply) || reply.status || clock.index!=i ||
            clock.code!=physical.clocks[i].code || strncmp(clock.name,physical.clocks[i].name,sizeof(clock.name))) {
            fprintf(stderr,"Clock %u mismatch: kernel %#x UA %d bytes %zu code %u name %.32s\n",
                    i,rc,reply.status,bytes,clock.code,clock.name);
            mismatch=true;
        }
    }
    for (unsigned d=0;d<2;++d) for (unsigned i=0,visible=0;i<physical.count[d];++i) {
        auto expected=physical.channel(d,i);
        if (omitAdat && d==capture && expected->group==4) continue;
        if (omitSpdif && d==capture && expected->group==5) continue;
        unsigned query[]={d,visible++};
        bytes=sizeof(reply);
        reply={};
        rc=IOConnectCallStructMethod(connection,160,query,sizeof(query),&reply,&bytes);
        UAD2ChannelInfo native{};
        memcpy(&native,reply.body,sizeof(native));
        if (rc || bytes!=sizeof(reply) || reply.status || native.id!=expected->id ||
            native.index!=query[1] || native.direction!=d || native.group!=expected->group ||
            strncmp(native.name,expected->name,sizeof(native.name))) {
            fprintf(stderr,"Channel %u/%u mismatch: kernel %#x UA %d bytes %zu id %#x name %.32s\n",
                    d,i,rc,reply.status,bytes,native.id,native.name);
            mismatch=true;
        }
    }
    if (mismatch) return 1;
    printf("Native selectors 158/159/160 match the physical Twin, %u capture, %u playback; mixer result %d\n",
           info.device.inputs,info.device.outputs,mixerFailed);
    return mixerFailed;
}

int main(int argc,char **argv)
{
    bool physicalOnly=argc==2 && !strcmp(argv[1],"--physical-clock-sample");
    bool clockSample=physicalOnly || (argc==2 && !strcmp(argv[1],"--clock-sample"));
    const uint64_t setupStart=clockSample ? clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) : 0;
    bool recover=argc==2 && !strcmp(argv[1],"--native-internal-clock");
    bool monitor=argc==2 && !strcmp(argv[1],"--verify-monitor");
    bool native=argc==2 && !strcmp(argv[1],"--native");
    bool nativeRate=argc==3 && !strcmp(argv[1],"--native-rate") &&
        argv[2][0]>='1' && argv[2][0]<='6' && !argv[2][1];
    bool routes=argc==2 && !strcmp(argv[1],"--verify-routes");
    bool selectRate=argc==3 && !strcmp(argv[1],"--check-rate") &&
        argv[2][0]>='1' && argv[2][0]<='6' && !argv[2][1];
    unsigned rate=(selectRate || nativeRate) ? static_cast<unsigned>(argv[2][0]-'0') : 2;
    bool startup = argc==2 && !strcmp(argv[1],"--check-startup");
    if (argc!=1 && !clockSample && !native && !startup && !monitor && !selectRate && !recover && !routes && !nativeRate) return 2;
    auto match = IOServiceMatching("IOUSBHostDevice");
    if (!match) return 1;
    int vendor = UA_USB_VENDOR, product = UA_USB_TWIN;
    auto vid = CFNumberCreate(nullptr, kCFNumberIntType, &vendor);
    auto pid = CFNumberCreate(nullptr, kCFNumberIntType, &product);
    CFDictionarySetValue(match, CFSTR("idVendor"), vid);
    CFDictionarySetValue(match, CFSTR("idProduct"), pid);
    CFRelease(vid);
    CFRelease(pid);
    auto dev = IOServiceGetMatchingService(kIOMainPortDefault, match);
    if (!dev) return 1;
    UAUsbDevice unit{};
    if (!clockSample && ua_usb_read_unit(dev, UA_USB_TWIN, &unit)) { IOObjectRelease(dev); return 1; }
    IOCFPlugInInterface **plugin = nullptr;
    SInt32 score = 0;
    auto rc = IOCreatePlugInInterfaceForService(dev, kIOUSBDeviceUserClientTypeID,
                       kIOCFPlugInInterfaceID, &plugin, &score);
    IOObjectRelease(dev);
    if (rc || !plugin) return 1;
    IOUSBDeviceInterface500 **usb = nullptr;
    auto hr = (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID500),
                                        reinterpret_cast<void **>(&usb));
    (*plugin)->Release(plugin);
    if (hr || !usb) return 1;
    if (clockSample) {
        // The invoking observer records the total process time as well.
        // Keep each successful operation distinguishable even when a read stalls.
        uint64_t last=setupStart;
        auto elapsed=[&last](const char *operation) {
            uint64_t now=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
            printf(" %s_us=%llu",operation,(unsigned long long)((now-last)/1000));
            last=now;
        };
        elapsed("usb_setup");
        uint32_t words[9]{};
        int bytes=transferControl(usb,0xc1,6,0,0,words,sizeof(words));
        printf(" physical_bytes=%d",bytes);
        elapsed("physical_clock");
        bool validRate=bytes==sizeof(words) && words[0]==0x2a2b4b4a && twin_nominal_hz(words[1]);
        if (validRate)
            printf(" physical_nominal=%u measured=%u",twin_nominal_hz(words[1]),words[2]);
        TwinMixerSnapshot snapshot{};
        int rc=snapshot.read(transferControl,usb);
        elapsed("physical_snapshot");
        printf(" physical_snapshot_status=%d",rc);
        if (!rc) printf(" physical_lock=%u",snapshot.lockState());
        (*usb)->Release(usb);
        elapsed("usb_close");
        if (physicalOnly) {
            puts("");
            return validRate && !rc ? 0 : 1;
        }
        auto service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("com_uaudio_driver_UAD2System"));
        elapsed("service_match");
        io_connect_t connection=IO_OBJECT_NULL;
        if (service) {
            auto opened=IOServiceOpen(service,mach_task_self(),0,&connection);
            elapsed("service_open");
            IOObjectRelease(service);
            if (!opened) {
                struct { int32_t status; uint32_t pad; UAD2AudioDeviceInfo device; } info{};
                size_t size=sizeof(info);
                auto status=IOConnectCallScalarMethod(connection,0,nullptr,0,nullptr,nullptr);
                elapsed("selector_0");
                if (!status) status=IOConnectCallStructMethod(connection,158,nullptr,0,&info,&size);
                elapsed("selector_158");
                printf(" provider_transport=%d provider_bytes=%zu",(int)status,size);
                if (!status && size==sizeof(info) && !info.status)
                    printf(" provider_nominal=%u provider_source=%u provider_lock=%u",
                           twin_nominal_hz(info.device.rate),info.device.source,info.device.lockState);
                else if (!status && size>=sizeof(info.status)) printf(" provider_status=%d",info.status);
                IOServiceClose(connection);
                elapsed("service_close");
            }
        }
        puts("");
        return 0;
    }
    IOUSBConfigurationDescriptorPtr cfg = nullptr;
    TwinAudioCatalog catalog{};
    int result = (*usb)->GetConfigurationDescriptorPtr(usb, 0, &cfg);
    if (!result && cfg)
        result = catalog.read(transferControl, usb, reinterpret_cast<uint8_t *>(cfg),
                              cfg->wTotalLength, unit.hardware_id,(native || routes) ? 2 : 0);
    if (routes) {
        bool ok=!result && catalog.hwid;
        for (unsigned code=2;ok && code<=6;code+=2) {
            TwinAudioCatalog wire{};
            ok=!wire.read(transferControl,usb,reinterpret_cast<uint8_t *>(cfg),
                          cfg->wTotalLength,unit.hardware_id,code) && wire.mapRingChannels(catalog);
            if (ok) printf("Physical %u Hz alternate routes: %u inputs, %u outputs mapped by channel ID into %u/%u native slots\n",
                           twin_nominal_hz(code),wire.count[capture],wire.count[playback],
                           catalog.count[capture],catalog.count[playback]);
            if (ok) for (unsigned dir=0;dir<2;++dir) {
                printf("  %s:",dir==capture ? "capture" : "playback");
                for (unsigned i=0;i<wire.count[dir];++i)
                    printf(" %s%s",i ? "| " : "",wire.channel(dir,i)->name);
                putchar('\n');
            }
        }
        (*usb)->Release(usb);
        return !ok;
    }
    if (!result && catalog.hwid && (startup || selectRate)) {
        printf("Preflight input rate code %u, measured %u Hz\n",catalog.rate,catalog.measuredHz);
        result=catalog.configureClock(transferControl,usb,[](){ usleep(50000); },rate,12,true,true);
        printf("Provider clock startup result %d, final rate code %u, measured %u Hz\n",
               result,catalog.rate,catalog.measuredHz);
    }
    TwinMixerSnapshot mixer{};
    int mixerStatus = mixer.read(transferControl, usb);
    unsigned sequence[2]{};
    bool mailboxReady=transferControl(usb,0xc1,4,0x602,0,&sequence[0],4)==4 &&
                      transferControl(usb,0xc1,4,0x603,0,&sequence[1],4)==4 &&
                      sequence[0]==sequence[1];
    if (result || !catalog.hwid) fprintf(stderr,"Twin audio catalog failed (%d)\n",result);
    else printf("Twin USB rate index %u, measured %u Hz\n",catalog.rate,catalog.measuredHz);
    printf("Mixer readback status %d", mixerStatus);
    if (!mixerStatus)
        printf(", clock lock enum %u, monitor raw %u, headphone raw %u, mute %u",
               mixer.lockState(),mixer.words[2]&255,(mixer.words[2]>>8)&255,(mixer.words[2]>>16)&1);
    puts("");
    if (!mixerStatus)
        printf("Physical preamp phantom 1/2: %u/%u\n",(mixer.words[0]>>3)&1,(mixer.words[0]>>9)&1);
    if (!mixerStatus) printf("Physical monitor/cue setting word 2: %08x\n",mixer.words[2]);
    printf("Mixer mailbox WR %u RD %u (%s)\n",sequence[0],sequence[1],
           mailboxReady ? "settled" : "unavailable or pending");
    if (catalog.hwid) for (const auto& fmt : catalog.formats)
        printf("interface %u alt %u endpoint %02x interval capacity %u bytes\n",
               fmt.interfaceNumber,fmt.alternate,fmt.endpoint,fmt.intervalBytes);
    for (unsigned i=0; catalog.hwid && i<catalog.clockCount; ++i)
        printf("clock %u code %u %s\n",i,catalog.clocks[i].code,catalog.clocks[i].name);
    for (unsigned d=0; d<2; ++d)
        for (unsigned i=0; catalog.hwid && i<catalog.count[d]; ++i) {
            auto ch=catalog.channel(d,i);
            printf("%s %u %04x %s\n",d==capture?"capture":"playback",i,ch->id,ch->name);
        }
    int invalid=result || !catalog.hwid || !mailboxReady || mixerStatus;
    if ((!native && !monitor && !recover && !nativeRate) || (monitor && invalid)) { (*usb)->Release(usb); return invalid; }
    auto service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("com_uaudio_driver_UAD2System"));
    if (!service) { (*usb)->Release(usb); return 1; }
    io_connect_t connection=IO_OBJECT_NULL;
    auto opened=IOServiceOpen(service,mach_task_self(),0,&connection);
    IOObjectRelease(service);
    if (opened) { (*usb)->Release(usb); return 1; }
    int comparison=compareNative(connection,catalog,unit.hardware_id,mixerStatus ? nullptr : &mixer,
                                 monitor ? usb : nullptr,recover,nativeRate ? rate : 0);
    (*usb)->Release(usb);
    IOServiceClose(connection);
    return comparison || !mailboxReady || mixerStatus || result;
}
