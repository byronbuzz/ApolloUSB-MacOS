#include "twin_stall.hpp"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach_time.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static void printFault(const char *name,const StallFailure& f) {
    if (!f.kind) return;
    printf("%s epoch=%" PRIu64 " kind=%" PRIu64 " tick=%" PRIu64 " direction=%" PRIu64
           " slot=%" PRIu64 " usbFrame=%" PRIu64 " busFrame=%" PRIu64 " packet=%" PRIu64
           " pending03=%#" PRIx64 " pending83=%#" PRIx64 " transferStatus=%#" PRIx64 " packetStatus=%#" PRIx64 " bytes=%" PRIu64 "/%" PRIu64 "\n",
           name,f.epoch,f.kind,f.tick,f.direction,f.slot,f.frame,f.busFrame,f.packet,
           f.pending03,f.pending83,f.transferStatus,f.packetStatus,f.actualBytes,f.requestedBytes);
}
static void printRun(const char *name,const StallRun& r) {
    if (!r.epoch) return;
    printf("%s epoch=%" PRIu64 " phase=%" PRIu64 " Hz=%" PRIu64 " head=%" PRIu64
           " visits=%" PRIu64 " visitTick=%" PRIu64 " pairs=%" PRIu64 " pairSlot=%" PRIu64
           " pairFrame=%" PRIu64 " samples=%" PRIu64 " wrapsDue=%" PRIu64 " terminal=%#" PRIx64 "\n",
           name,r.epoch,r.phase,r.rate,r.head,r.workerVisits,r.lastWorkerTick,r.pairsProcessed,
           r.lastPairSlot,r.lastPairFrame,r.samples,r.wrapDue,r.terminalStatus);
    for (unsigned d=0;d<2;++d) {
        const auto& p=r.pipe[d];
        printf("  EP%s attempts=%" PRIu64 " submitReturns=%" PRIu64 " completions=%" PRIu64
               " lastCompletedFrame=%" PRIu64 " completionTick=%" PRIu64
               " pending=%#" PRIx64 " done=%#" PRIx64 " slotFrames=",d?"83":"03",p.attempts,
               p.submitReturns,p.completions,p.lastCompletedFrame,p.lastCompletedTick,p.pending,p.done);
        for (unsigned i=0;i<8;++i) printf("%s%" PRIu64,i?",":"",p.frame[i]);
        puts("");
    }
    const char *const names[]={"wrap","period","hardwareNotification"};
    for (unsigned i=0;i<3;++i) {
        const auto& c=r.call[i];
        printf("  %s entered=%" PRIu64 " returned=%" PRIu64 " event=%#" PRIx64
               " entryTick=%" PRIu64 " returnTick=%" PRIu64 "\n",names[i],c.entered,c.returned,
               c.event,c.entryTick,c.returnTick);
    }
    printFault("  first",r.first); printFault("  latest",r.latest);
}
static int snapshot() {
    io_iterator_t it=0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("UADResearchOcto"),&it)) return 1;
    unsigned found=0;
    while (auto service=IOIteratorNext(it)) {
        CFTypeRef data=IORegistryEntryCreateCFProperty(service,CFSTR("UADUSBTwinStallSnapshot"),nullptr,0);
        IOObjectRelease(service);
        if (!data) continue;
        TwinStallSnapshot s;
        size_t bytes=CFGetTypeID(data)==CFDataGetTypeID() ? CFDataGetLength((CFDataRef)data) : 0;
        if (bytes>=sizeof(s.version) && bytes<=sizeof(s))
            memcpy(&s,CFDataGetBytePtr((CFDataRef)data),bytes);
        CFRelease(data);
        if (!s.matchesSize(bytes)) { fputs("Unrecognised Twin snapshot format\n",stderr); continue; }
        ++found;
        printf("hostTick=%" PRIu64 " version=%" PRIu64 "\n",mach_absolute_time(),s.version);
        printRun("live",s.live); printRun("beforeDrain",s.beforeDrain);
        printFault("retainedFirst",s.retainedFirst);
        const auto& r=s.recovery;
        if (r.epoch) printf("recovery epoch=%" PRIu64 " refused=%" PRIu64 " busBefore=%" PRIu64
            " busAfter=%" PRIu64 " drained=%" PRIu64 " priming=%" PRIu64 " selected=%" PRIu64 "\n",
            r.epoch,r.refused,r.beforeDrain,r.afterDrain,r.drainingSucceeded,r.priming,r.selected);
    }
    IOObjectRelease(it);
    if (found!=1) fprintf(stderr,"Expected one Twin diagnostic property, read %u\n",found);
    return found!=1;
}
// Read the stock logger only when requested after a stop. Normal polling only reads IORegistry.
static bool readEob(io_connect_t c) {
    struct Entry { uint32_t id; uint16_t seq; uint8_t facility,level; uint64_t time,args[4]; };
    static_assert(sizeof(Entry)==48);
    uint32_t end=0,capacity=0; size_t bytes=4;
    if (IOConnectCallScalarMethod(c,0,nullptr,0,nullptr,nullptr) ||
        IOConnectCallStructMethod(c,146,nullptr,0,&end,&bytes) || bytes!=4) return false;
    bytes=4;
    if (IOConnectCallStructMethod(c,151,nullptr,0,&capacity,&bytes) || bytes!=4 || !capacity) return false;
    unsigned found=0;
    for (uint32_t pos=end>capacity ? end-capacity : 0;pos<end;) {
        Entry block[84]; uint32_t n=end-pos<84 ? end-pos : 84;
        uint32_t request[]={0,0,n,pos}; bytes=n*sizeof(Entry);
        if (IOConnectCallStructMethod(c,149,request,sizeof(request),block,&bytes) || bytes!=n*sizeof(Entry)) return false;
        for (unsigned i=0;i<n;++i) {
            const Entry& e=block[i];
            if (e.seq!=static_cast<uint16_t>(pos+i)) return false;
            if (e.id!=0x250c95) continue;
            ++found;
            printf("seq=%u logTime=%" PRIu64 " index=%" PRIu64 " statusWord=%#" PRIx64
                   " engineStamp=%" PRIu64 " delta=%" PRIu64 "\n",pos+i,e.time,
                   e.args[0],e.args[1],e.args[2],e.args[3]);
        }
        pos+=n;
    }
    printf("EOB entries=%u end=%u capacity=%u\n",found,end,capacity);
    return true;
}
int main(int argc,char **argv) {
    if (argc==1) return snapshot();
    if (argc!=2 || strcmp(argv[1],"--eob")) { fputs("Usage: twin-stall-read [--eob]\n",stderr); return 2; }
    auto service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("com_uaudio_driver_UAD2System"));
    if (!service) return 1;
    io_connect_t c=0;
    auto rc=IOServiceOpen(service,mach_task_self(),0,&c);
    IOObjectRelease(service);
    if (rc) return 1;
    bool ok=readEob(c);
    IOServiceClose(c);
    if (!ok) fputs("Incomplete UA end-of-buffer log read\n",stderr);
    return !ok;
}
