// Standalone packet-cadence check. Claims only the two idle streaming interfaces
// on the operational Twin. Discards capture and transmits digital silence.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdio.h>
#include <string.h>
#include "usb_device.h"
#include "twin_packets.h"

enum { depth=8, packets=8, input=1, batches=256 };
typedef IOUSBInterfaceInterface500 **Interface;
struct Stream {
    Interface iface;
    CFRunLoopSourceRef source;
    UInt8 pipe;
    int opened, selected;
};
struct Slot {
    unsigned dir;
    int pending, ready;
    IOReturn result;
    IOUSBIsocFrame list[packets];
    unsigned char data[packets*2288];
};
static struct Slot slots[depth][2];
static struct Stream streams[2];
static unsigned long long nextFrame[2];

static void complete(void *ctx, IOReturn result, void *arg)
{
    (void)arg;
    struct Slot *slot=ctx;
    slot->pending=0;
    slot->ready=1;
    slot->result=result;
}
static int submit(struct Slot *s)
{
    struct Stream *d=&streams[s->dir];
    s->ready=0;
    IOReturn rc=(s->dir==input ? (*d->iface)->ReadIsochPipeAsync : (*d->iface)->WriteIsochPipeAsync)
        (d->iface,d->pipe,s->data,nextFrame[s->dir]++,packets,s->list,complete,s);
    if (rc) {
        fprintf(stderr,"Interface %u frame %llu submit %#x, requested bytes:",
                s->dir + 2, nextFrame[s->dir] - 1, rc);
        for (unsigned i=0; i<packets; ++i) fprintf(stderr," %u",s->list[i].frReqCount);
        fputc('\n',stderr);
        return 1;
    }
    s->pending=1;
    return 0;
}
static int interfaces(unsigned code)
{
    CFMutableDictionaryRef match=IOServiceMatching("IOUSBHostDevice");
    int vid=UA_USB_VENDOR,pid=UA_USB_TWIN;
    CFNumberRef v=CFNumberCreate(NULL,kCFNumberIntType,&vid),p=CFNumberCreate(NULL,kCFNumberIntType,&pid);
    CFDictionarySetValue(match,CFSTR("idVendor"),v); CFDictionarySetValue(match,CFSTR("idProduct"),p);
    CFRelease(v); CFRelease(p);
    io_service_t dev=IOServiceGetMatchingService(kIOMainPortDefault,match);
    io_iterator_t children;
    if (!dev) return 1;
    kern_return_t kr=IORegistryEntryGetChildIterator(dev,kIOServicePlane,&children);
    IOObjectRelease(dev);
    if (kr) return 1;
    io_object_t it;
    while ((it=IOIteratorNext(children))) {
        CFNumberRef n=IORegistryEntryCreateCFProperty(it,CFSTR("bInterfaceNumber"),NULL,0);
        int num=0;
        if (n) { CFNumberGetValue(n,kCFNumberIntType,&num); CFRelease(n); }
        if ((num==2 || num==3) && !streams[num-2].iface) {
            IOCFPlugInInterface **plugin=NULL; SInt32 score=0;
            if (!IOCreatePlugInInterfaceForService(it,kIOUSBInterfaceUserClientTypeID,kIOCFPlugInInterfaceID,&plugin,&score) && plugin) {
                (*plugin)->QueryInterface(plugin,CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID500),(void **)&streams[num-2].iface);
                (*plugin)->Release(plugin);
            }
        }
        IOObjectRelease(it);
    }
    IOObjectRelease(children);
    for (unsigned d=0;d<2;++d) {
        struct Stream *s=&streams[d];
        UInt8 alt=255;
        if (!s->iface || (*s->iface)->USBInterfaceOpen(s->iface)) return 1;
        s->opened=1;
        if ((*s->iface)->GetAlternateSetting(s->iface,&alt) || alt!=0) return 1;
    }
    for (int d=1;d>=0;--d) {
        struct Stream *s=&streams[d];
        if ((*s->iface)->SetAlternateInterface(s->iface,twin_stream_alt(code,d))) return 1;
        s->selected=1;
        UInt8 count=0;
        if ((*s->iface)->GetNumEndpoints(s->iface,&count) || count!=1) return 1;
        UInt8 dir=0,num=0,type=0,interval=0; UInt16 max=0;
        if ((*s->iface)->GetPipeProperties(s->iface,1,&dir,&num,&type,&max,&interval) ||
            num!=3 || dir!=d || type!=kUSBIsoc || interval!=1) return 1;
        s->pipe=1;
        if ((*s->iface)->CreateInterfaceAsyncEventSource(s->iface,&s->source)) return 1;
        CFRunLoopAddSource(CFRunLoopGetCurrent(),s->source,kCFRunLoopDefaultMode);
    }
    return 0;
}
static int run(unsigned code)
{
    unsigned hz=twin_nominal_hz(code);
    unsigned inStride=(code<=2 ? 22u : (code<=4 ? 16u : 8u))*4;
    unsigned outStride=(code<=4 ? 10u : 6u)*4;
    if (interfaces(code)) { fputs("Could not exclusively open idle Twin streaming interfaces\n",stderr); return 1; }
    UInt64 frame=0; AbsoluteTime at;
    if ((*streams[input].iface)->GetBusFrameNumber(streams[input].iface,&frame,&at)) return 1;
    nextFrame[0]=nextFrame[1]=frame+16;
    for (unsigned i=0;i<depth;++i) for (int d=1;d>=0;--d) {
        struct Slot *s=&slots[i][d]; s->dir=d;
        for (unsigned j=0;j<packets;++j) s->list[j].frReqCount=d ? 2288 : twin_initial_frames(hz,i*packets+j)*outStride;
        if (submit(s)) return 1;
    }
    unsigned hist[257]={}, total[2]={}, first=~0u, end=batches+400+depth;
    for (unsigned n=0;n<end;++n) {
        struct Slot *out=&slots[n%depth][0],*in=&slots[n%depth][1];
        CFAbsoluteTime until=CFAbsoluteTimeGetCurrent()+1;
        while ((!in->ready || !out->ready) && CFAbsoluteTimeGetCurrent()<until)
            CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.010,true);
        if (!in->ready || !out->ready || (in->result && in->result!=kIOReturnUnderrun) || out->result) {
            fprintf(stderr,"Batch %u completion IN %d/0x%x OUT %d/0x%x\n",n,in->ready,in->result,out->ready,out->result); return 1;
        }
        unsigned batchBytes=0;
        for (unsigned j=0;j<packets;++j) batchBytes+=in->list[j].frActCount;
        if (first==~0u && batchBytes) {
            first=n; end=first+depth+1+batches;
            printf("First capture arrived in USB batch %u\n",first);
        }
        int priming=first==~0u;
        if (priming && n>=400) { fputs("Capture clock did not start\n",stderr); return 1; }
        for (unsigned j=0;j<packets;++j) {
            IOUSBIsocFrame *r=&in->list[j],*t=&out->list[j];
            int frames=twin_capture_frames(r->frStatus,r->frActCount,2288,inStride,1024,outStride);
            if (frames<0 || t->frStatus || t->frActCount!=t->frReqCount) {
                fprintf(stderr,"Batch %u packet %u IN %x %u/%u OUT %x %u/%u\n",n,j,r->frStatus,r->frActCount,r->frReqCount,t->frStatus,t->frActCount,t->frReqCount); return 1;
            }
            if (!priming && n>first+depth) {
                ++hist[frames]; total[1]+=frames; total[0]+=t->frActCount/outStride;
            }
            t->frReqCount=(priming ? twin_initial_frames(hz,(n+depth)*packets+j) : (unsigned)frames)*outStride;
        }
        if (n+depth<end && (submit(in) || submit(out))) return 1;
    }
    printf("Completed %u paired microframes, capture %u frames, playback %u silent frames\n",batches*packets,total[1],total[0]);
    for (unsigned i=0;i<257;++i) if (hist[i]) printf("%u frames: %u packets\n",i,hist[i]);
    unsigned expected=batches*packets*hz/8000;
    // First feedback and the queued startup packets were accounted for separately.
    unsigned tolerance=2+expected/400;
    return total[1]+tolerance<expected || total[1]>expected+tolerance ||
           total[0]+tolerance<expected || total[0]>expected+tolerance;
}
int main(int argc,char **argv)
{
    unsigned rate=2;
    if (argc==2 && argv[1][0]>='1' && argv[1][0]<='6' && !argv[1][1])
        rate=(unsigned)(argv[1][0]-'0');
    else if (argc!=1) return 2;
    int rc=run(rate);
    for (int d=0;d<2;++d) if (streams[d].pipe) {
        int pending=0;
        for (unsigned i=0;i<depth;++i) pending|=slots[i][d].pending;
        if (pending) (*streams[d].iface)->AbortPipe(streams[d].iface,streams[d].pipe);
    }
    for (unsigned i=0;i<depth;++i) for (int d=0;d<2;++d)
        while (slots[i][d].pending) CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.02,true);
    for (int d=0;d<2;++d) {
        struct Stream *s=&streams[d];
        if (s->source) { CFRunLoopRemoveSource(CFRunLoopGetCurrent(),s->source,kCFRunLoopDefaultMode); CFRelease(s->source); }
        if (s->selected && (*s->iface)->SetAlternateInterface(s->iface,0)) rc=1;
        if (s->opened && (*s->iface)->USBInterfaceClose(s->iface)) rc=1;
        if (s->iface) (*s->iface)->Release(s->iface);
    }
    return rc;
}
