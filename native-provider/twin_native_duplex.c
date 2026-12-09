// Exercise only the HAL device whose UID is published by the stock UA IOAudioEngine.
// The optional maintenance rate is applied only to the identified idle Twin.
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/audio/IOAudioDefines.h>
#include <mach/mach_time.h>
#include <math.h>
#include "twin_packets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct CallbackTime {
    uint64_t tick;
    AudioTimeStamp input, output;
    unsigned frames;
};

struct ProbeWindow {
    double folded[511], energy;
    unsigned samples;
    uint64_t firstTick;
};

static double probeCorrelation(const float *pattern, const double *folded, double energy,
                               unsigned samples, double *matchedAmplitude)
{
    double best=0;
    for (unsigned lag=0;lag<511;++lag) {
        double dot=0;
        for (unsigned j=0;j<511;++j) dot+=folded[j]*pattern[(j+lag)%511];
        if (fabs(dot)>best) best=fabs(dot);
    }
    *matchedAmplitude=samples ? best/samples : 0;
    return samples && energy>0 ? best/sqrt(energy*samples) : 0;
}

static void printCallback(const char *label, const struct CallbackTime *t)
{
    if (!t->tick) return;
    printf("Callback %s tick=%llu frames=%u input_sample=%.0f input_host=%llu input_flags=%u "
           "output_sample=%.0f output_host=%llu output_flags=%u\n", label,
           (unsigned long long)t->tick, t->frames, t->input.mSampleTime,
           (unsigned long long)t->input.mHostTime, (unsigned)t->input.mFlags,
           t->output.mSampleTime, (unsigned long long)t->output.mHostTime, (unsigned)t->output.mFlags);
}

struct Result {
    struct CallbackTime first, last;
    struct { struct CallbackTime before, after; } gaps[8];
    unsigned calls, frames, faults, inputs, outputs;
    Float64 lastInput, lastOutput;
    unsigned lastCount;
    unsigned discontinuities;
    Float64 firstBadInput, firstBadOutput;
    uint64_t firstTick, lastTick, longestGap;
    int probeVirtual;
    int probeMonitor;
    int meterAnalog;
    double channelEnergy[4];
    unsigned meterFrames;
    unsigned windowFrames, windowCount, readyWindows;
    double windowEnergy[20][4];
    float pattern[511];
    double folded[3][511], inputEnergy[3];
    unsigned observedSamples;
    struct ProbeWindow *probeWindows;
    unsigned probeRate, probeCapacity;
};

static void fillProbePattern(float pattern[511])
{
    unsigned state=511;
    for (unsigned i=0;i<511;++i) {
        pattern[i]=(state&1) ? 1.f : -1.f;
        state=(state>>1)|(((state^(state>>4))&1)<<8);
    }
}
static OSStatus readProperty(AudioObjectID obj,AudioObjectPropertySelector sel,AudioObjectPropertyScope scope,
                             void *value,UInt32 size)
{
    AudioObjectPropertyAddress a={sel,scope,kAudioObjectPropertyElementMain};
    UInt32 actual=size;
    OSStatus rc=AudioObjectGetPropertyData(obj,&a,0,NULL,&actual,value);
    return rc ? rc : actual==size ? noErr : kAudioHardwareBadPropertySizeError;
}

static AudioDeviceID nativeDevice(void)
{
    io_iterator_t iterator;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,
        IOServiceMatching("com_uaudio_driver_UAD2AudioEngine"),&iterator)) return 0;
    io_service_t engine;
    AudioDeviceID device=0;
    while ((engine=IOIteratorNext(iterator))) {
        CFTypeRef uid=IORegistryEntryCreateCFProperty(engine,CFSTR(kIOAudioEngineGlobalUniqueIDKey),NULL,0);
        IOObjectRelease(engine);
        if (!uid || CFGetTypeID(uid)!=CFStringGetTypeID()) { if (uid) CFRelease(uid); continue; }
        AudioObjectPropertyAddress a={kAudioHardwarePropertyTranslateUIDToDevice,
                kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
        UInt32 size=sizeof(AudioDeviceID);
        AudioDeviceID found=0;
        OSStatus r=AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,sizeof(uid),&uid,&size,&found);
        CFRelease(uid);
        if (r || !found) continue;
        if (device) { device=0; break; }
        device=found;
    }
    IOObjectRelease(iterator);
    return device;
}
static int channelCount(AudioDeviceID device,AudioObjectPropertyScope scope)
{
    AudioObjectPropertyAddress a={kAudioDevicePropertyStreamConfiguration,scope,kAudioObjectPropertyElementMain};
    UInt32 size=0;
    if (AudioObjectGetPropertyDataSize(device,&a,0,NULL,&size) || size<sizeof(AudioBufferList)) return -1;
    AudioBufferList *list=malloc(size);
    if (!list) return -1;
    int channels=0;
    if (AudioObjectGetPropertyData(device,&a,0,NULL,&size,list)) channels=-1;
    else for (UInt32 i=0;i<list->mNumberBuffers;++i) channels+=list->mBuffers[i].mNumberChannels;
    free(list);
    return channels;
}
// Use only the Twin's named virtual loopback, with one interleaved Float32
// stream in each direction. Reject other maps and sample representations.
static int channelReady(AudioDeviceID dev,AudioObjectPropertyScope scope,unsigned channels,
                        unsigned element,CFStringRef expected)
{
    AudioStreamID stream=0;
    AudioStreamBasicDescription fmt={0};
    if (readProperty(dev,kAudioDevicePropertyStreams,scope,&stream,sizeof(stream)) ||
        readProperty(stream,kAudioStreamPropertyVirtualFormat,kAudioObjectPropertyScopeGlobal,&fmt,sizeof(fmt)) ||
        fmt.mFormatID!=kAudioFormatLinearPCM || fmt.mFormatFlags!=(kAudioFormatFlagIsFloat|kAudioFormatFlagIsPacked) ||
        fmt.mBitsPerChannel!=32 || fmt.mChannelsPerFrame!=channels || fmt.mBytesPerFrame!=channels*sizeof(float)) return 0;
    AudioObjectPropertyAddress a={kAudioObjectPropertyElementName,scope,element};
    CFStringRef name=NULL;
    UInt32 bytes=sizeof(name);
    if (AudioObjectGetPropertyData(dev,&a,0,NULL,&bytes,&name) || !name) return 0;
    int matched=CFEqual(name,expected);
    CFRelease(name);
    return matched;
}
static OSStatus duplex(AudioDeviceID dev,const AudioTimeStamp *now,const AudioBufferList *input,
                       const AudioTimeStamp *inTime,AudioBufferList *output,const AudioTimeStamp *outTime,void *ctx)
{
    (void)dev; (void)now;
    struct Result *r=ctx;
    unsigned faultsBefore=r->faults;
    uint64_t tick=mach_absolute_time();
    if (!r->firstTick) r->firstTick=tick;
    if (r->lastTick && tick-r->lastTick>r->longestGap) r->longestGap=tick-r->lastTick;
    r->lastTick=tick;
    unsigned in=0,out=0,inChannels=0,outChannels=0;
    if (!input || !output) { ++r->faults; return noErr; }
    // HAL's IOProc buffers use native 32-bit PCM. Count complete interleaved
    // frames per stream. A stream with a different quantum invalidates the run.
    for (unsigned d=0;d<2;++d) {
        const AudioBufferList *list=d ? output : input;
        unsigned n=0,channels=0;
        for (UInt32 i=0;i<list->mNumberBuffers;++i) {
            const AudioBuffer *b=&list->mBuffers[i];
            if (!b->mData || !b->mNumberChannels) { ++r->faults; continue; }
            unsigned stride=4*b->mNumberChannels, count=b->mDataByteSize/stride;
            if (!count || b->mDataByteSize%stride || (i && n!=count)) ++r->faults;
            channels+=b->mNumberChannels;
            n=count;
            if (d) memset(b->mData,0,b->mDataByteSize);
        }
        if (d) { out=n; outChannels=channels; } else { in=n; inChannels=channels; }
    }
    if (inChannels!=r->inputs || outChannels!=r->outputs || in!=out || !inTime || !outTime ||
        !(inTime->mFlags & kAudioTimeStampSampleTimeValid) ||
        !(outTime->mFlags & kAudioTimeStampSampleTimeValid)) { ++r->faults; return noErr; }
    if (r->meterAnalog && input->mNumberBuffers==1 && !r->faults && r->frames>=8192) {
        const float *pcm=input->mBuffers[0].mData;
        for (unsigned i=0;i<in;++i) {
            for (unsigned ch=0;ch<4;++ch) {
                double sample=pcm[i*inChannels+ch];
                double energy=sample*sample;
                r->channelEnergy[ch]+=energy;
                if (r->windowFrames && r->windowCount<20) r->windowEnergy[r->windowCount][ch]+=energy;
            }
            ++r->meterFrames;
            if (r->windowFrames && r->windowCount<20 && r->meterFrames%r->windowFrames==0) {
                ++r->windowCount;
                __atomic_store_n(&r->readyWindows,r->windowCount,__ATOMIC_RELEASE);
            }
        }
    }
    if (r->probeVirtual && input->mNumberBuffers==1 && output->mNumberBuffers==1 && r->faults==faultsBefore) {
        const float *record=input->mBuffers[0].mData;
        float *play=output->mBuffers[0].mData;
        for (unsigned i=0;i<in;++i) {
            unsigned phase=(r->frames+i)%511;
            play[i*outChannels+4]=r->pattern[phase]/16384.f;
            if (r->frames+i<8192) continue;
            const unsigned channels[]={4,2,3}; // VIRTUAL 1, MON L, MON R
            if (r->probeWindows) {
                unsigned index=r->observedSamples/r->probeRate;
                // Extra samples from a delayed stop share the final window.
                if (index>=r->probeCapacity) index=r->probeCapacity-1;
                struct ProbeWindow *w=&r->probeWindows[index];
                if (!w->samples) w->firstTick=tick;
                double sample=record[i*inChannels+4];
                w->folded[phase]+=sample;
                w->energy+=sample*sample;
                ++w->samples;
            }
            for (unsigned ch=0;ch<(r->probeMonitor ? 3u : 1u);++ch) {
                double sample=record[i*inChannels+channels[ch]];
                r->folded[ch][phase]+=sample;
                r->inputEnergy[ch]+=sample*sample;
            }
            ++r->observedSamples;
        }
    }
    if (r->calls && (inTime->mSampleTime-r->lastInput!=r->lastCount ||
                     outTime->mSampleTime-r->lastOutput!=r->lastCount)) {
        if (!r->discontinuities) {
            r->firstBadInput=inTime->mSampleTime-r->lastInput;
            r->firstBadOutput=outTime->mSampleTime-r->lastOutput;
        }
        if (r->discontinuities<sizeof(r->gaps)/sizeof(r->gaps[0])) {
            r->gaps[r->discontinuities].before=r->last;
            r->gaps[r->discontinuities].after=(struct CallbackTime){tick,*inTime,*outTime,in};
        }
        ++r->discontinuities;
        ++r->faults;
    }
    r->last=(struct CallbackTime){tick,*inTime,*outTime,in};
    if (!r->calls) r->first=r->last;
    r->lastInput=inTime->mSampleTime; r->lastOutput=outTime->mSampleTime;
    r->lastCount=in; r->frames+=in; ++r->calls;
    return noErr;
}
int main(int argc,char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--clock-sample")) {
        AudioDeviceID device = nativeDevice();
        Float64 nominal = 0;
        UInt32 running = 0;
        if (!device || readProperty(device, kAudioDevicePropertyNominalSampleRate,
                                    kAudioObjectPropertyScopeGlobal, &nominal, sizeof(nominal)) ||
            readProperty(device, kAudioDevicePropertyDeviceIsRunningSomewhere,
                         kAudioObjectPropertyScopeGlobal, &running, sizeof(running))) return 1;
        AudioTimeStamp stamp = {0};
        OSStatus rc = AudioDeviceGetCurrentTime(device, &stamp);
        mach_timebase_info_data_t scale;
        mach_timebase_info(&scale);
        printf("device=%u nominal=%.0f running=%u timestamp_status=%d", device, nominal, running, (int)rc);
        if (running && !rc && (stamp.mFlags & kAudioTimeStampSampleHostTimeValid) == kAudioTimeStampSampleHostTimeValid)
            printf(" sample=%.6f host_ticks=%llu numer=%u denom=%u", stamp.mSampleTime,
                   (unsigned long long)stamp.mHostTime, scale.numer, scale.denom);
        puts("");
        return 0;
    }
    unsigned requested=0;
    int watchVirtual=argc>1 && !strcmp(argv[argc-1],"--watch-virtual-monitor");
    int monitorProbe=watchVirtual || (argc>1 && !strcmp(argv[argc-1],"--measure-virtual-monitor"));
    int probe=monitorProbe || (argc>1 && !strcmp(argv[argc-1],"--verify-virtual"));
    int watch=watchVirtual || (argc>1 && !strcmp(argv[argc-1],"--watch-analog"));
    int meter=watch || (argc>1 && !strcmp(argv[argc-1],"--meter-analog"));
    int rateArgs=argc-(probe || meter);
    unsigned holdSeconds=0;
    if (rateArgs==3 && !strcmp(argv[1],"--hold-seconds") && !meter && !monitorProbe) {
        char *end=NULL;
        long seconds=strtol(argv[2],&end,10);
        if (end==argv[2] || *end || seconds<2 || seconds>7200) return 2;
        holdSeconds=(unsigned)seconds;
    } else if (rateArgs==3 && !strcmp(argv[1],"--rate")) {
        for (unsigned i=1;i<=6;++i) {
            char hz[16];
            snprintf(hz,sizeof(hz),"%u",twin_nominal_hz(i));
            if (!strcmp(argv[2],hz)) requested=twin_nominal_hz(i);
        }
        if (!requested) return 2;
    } else if (rateArgs!=1) return 2;
    AudioDeviceID device=nativeDevice();
    if (!device) { fputs("Stock UA audio engine has no unique registered HAL device\n",stderr); return 1; }
    Float64 rate=0; UInt32 running=1;
    if (readProperty(device,kAudioDevicePropertyNominalSampleRate,kAudioObjectPropertyScopeGlobal,&rate,sizeof(rate)) ||
        readProperty(device,kAudioDevicePropertyDeviceIsRunningSomewhere,kAudioObjectPropertyScopeGlobal,&running,sizeof(running)) ||
        running) {
        fprintf(stderr,"Native device unavailable for exclusive verification (running %u, rate %.0f)\n",running,rate); return 1;
    }
    struct Result result={0};
    // The Twin's 176.4/192 kHz USB alternates omit all four virtual routes.
    // The stock HAL still names their fixed ring slots.
    if (probe && (requested ? requested : rate)>96000) {
        fputs("The active USB rate has no VIRTUAL 1 loopback\n",stderr);
        return 2;
    }
    if (requested && requested!=rate) {
        Float64 target=requested;
        AudioObjectPropertyAddress a={kAudioDevicePropertyNominalSampleRate,
            kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
        OSStatus set=AudioObjectSetPropertyData(device,&a,0,NULL,sizeof(target),&target);
        if (set) { fprintf(stderr,"HAL rejected %.0f Hz: %d\n",target,(int)set); return 1; }
        for (unsigned poll=0;poll<100 && rate!=target;++poll) {
            usleep(20000);
            if (readProperty(device,a.mSelector,a.mScope,&rate,sizeof(rate))) return 1;
        }
        if (rate!=target) { fprintf(stderr,"HAL retained %.0f Hz after %.0f Hz request\n",rate,target); return 1; }
    }
    unsigned code=1;
    while (code<=6 && twin_nominal_hz(code)!=rate) ++code;
    if (code>6) return 1;
    // The manager hides the eight ADAT inputs in S/PDIF mode or the two
    // S/PDIF inputs in ADAT mode. The inventory client checks their route IDs.
    result.outputs=10;
    int inputs=channelCount(device,kAudioDevicePropertyScopeInput);
    int outputs=channelCount(device,kAudioDevicePropertyScopeOutput);
    printf("HAL rate %.0f Hz, %d inputs, %d outputs\n",rate,inputs,outputs);
    if ((inputs!=14 && inputs!=20 && inputs!=22) || outputs!=(int)result.outputs) return 1;
    result.inputs=(unsigned)inputs;
    if (probe) {
        if (!channelReady(device,kAudioDevicePropertyScopeOutput,result.outputs,5,CFSTR("VIRTUAL 1")) ||
            !channelReady(device,kAudioDevicePropertyScopeInput,result.inputs,5,CFSTR("VIRTUAL 1"))) {
            fputs("Could not verify both VIRTUAL 1 channels and their PCM formats\n",stderr);
            return 1;
        }
        result.probeVirtual=1;
        result.probeMonitor=monitorProbe;
        if (monitorProbe &&
            (!channelReady(device,kAudioDevicePropertyScopeInput,result.inputs,3,CFSTR("MON L")) ||
             !channelReady(device,kAudioDevicePropertyScopeInput,result.inputs,4,CFSTR("MON R")))) return 1;
        fillProbePattern(result.pattern);
    }
    if (meter) {
        CFStringRef names[]={CFSTR("MIC/LINE/HIZ 1"),CFSTR("MIC/LINE 2"),CFSTR("MON L"),CFSTR("MON R")};
        for (unsigned i=0;i<4;++i)
            if (!channelReady(device,kAudioDevicePropertyScopeInput,result.inputs,i+1,names[i])) return 1;
        result.meterAnalog=1;
        if (watch) result.windowFrames=(unsigned)rate;
    }
    AudioDeviceIOProcID proc=NULL;
    if (holdSeconds && probe) {
        result.probeRate=(unsigned)rate;
        result.probeCapacity=holdSeconds+1;
        result.probeWindows=calloc(result.probeCapacity,sizeof(*result.probeWindows));
        if (!result.probeWindows) return 1;
    }
    OSStatus rc=AudioDeviceCreateIOProcID(device,duplex,&result,&proc);
    if (rc) return 1;
    OSStatus started=AudioDeviceStart(device,proc);
    OSStatus stopped=noErr;
    int rateChanged=0;
    if (!started) {
        if (watch) {
            unsigned next=0;
            for (unsigned poll=0;poll<240 && next<20;++poll) {
                usleep(100000);
                unsigned ready=__atomic_load_n(&result.readyWindows,__ATOMIC_ACQUIRE);
                while (next<ready) {
                    printf("Second %u:",next+1);
                    for (unsigned ch=0;ch<4;++ch)
                        printf(" %.2f",10*log10(result.windowEnergy[next][ch]/result.windowFrames));
                    putchar('\n'); fflush(stdout); ++next;
                }
            }
        } else if (holdSeconds) {
            fflush(stdout);
            for (unsigned elapsed=0;elapsed<holdSeconds;++elapsed) {
                sleep(1);
                Float64 observedRate=0;
                if (readProperty(device,kAudioDevicePropertyNominalSampleRate,kAudioObjectPropertyScopeGlobal,
                                 &observedRate,sizeof(observedRate)) || observedRate!=rate) {
                    fprintf(stderr,"HAL nominal rate changed at second %u (%.0f Hz)\n",elapsed+1,observedRate);
                    rateChanged=1;
                    break;
                }
            }
        } else usleep(1500000);
        stopped=AudioDeviceStop(device,proc);
    }
    OSStatus removed=AudioDeviceDestroyIOProcID(device,proc);
    if (removed || started || stopped) {
        fprintf(stderr,"IOProc start %d, stop %d (attempted %d), removal %d\n",
                (int)started,(int)stopped,!started,(int)removed);
        return 1;
    }
    printf("Native duplex: %u callbacks, %u frames, %u buffer/timestamp errors\n",result.calls,result.frames,result.faults);
    if (result.discontinuities) printf("Sample-time discontinuities %u; first input/output deltas %.0f/%.0f frames, final quantum %u\n",
        result.discontinuities,result.firstBadInput,result.firstBadOutput,result.lastCount);
    if (result.calls<2 || result.lastTick<=result.firstTick) return 1;
    mach_timebase_info_data_t timebase;
    if (mach_timebase_info(&timebase)!=KERN_SUCCESS) return 1;
    double secondsPerTick=1e-9*timebase.numer/timebase.denom;
    if (holdSeconds || result.discontinuities) {
        printf("Mach host timebase numer=%u denom=%u\n",timebase.numer,timebase.denom);
        printCallback("first",&result.first);
        for (unsigned i=0;i<result.discontinuities && i<sizeof(result.gaps)/sizeof(result.gaps[0]);++i) {
            printf("Timeline gap %u of %u\n",i+1,result.discontinuities);
            printCallback("before-gap",&result.gaps[i].before);
            printCallback("after-gap",&result.gaps[i].after);
        }
        printCallback("last",&result.last);
    }
    double span=(result.lastTick-result.firstTick)*secondsPerTick;
    double measured=(result.frames-result.lastCount)/span;
    printf("Active callback span %.3f s, observed %.0f frames/s, longest gap %.1f ms\n",
            span,measured,1000*result.longestGap*secondsPerTick);
    // A short burst or stale HAL clock can produce contiguous sample counters.
    // Require at least one second of delivery and cadence within 2% of nominal.
    if (meter) {
        if (!result.meterFrames || (watch && result.readyWindows!=20)) return 1;
        printf("RMS dBFS (input 1, input 2, monitor L, monitor R):");
        for (unsigned ch=0;ch<4;++ch)
            printf(" %.2f",10*log10(result.channelEnergy[ch]/result.meterFrames));
        putchar('\n');
    }
    const char *probeNames[]={"VIRTUAL 1","MON L","MON R"};
    int referenceValid=1;
    for (unsigned ch=0;result.probeVirtual && ch<(monitorProbe ? 3u : 1u);++ch) {
        if (!result.observedSamples) return 1;
        double amplitude;
        double correlation=probeCorrelation(result.pattern,result.folded[ch],result.inputEnergy[ch],
                                            result.observedSamples,&amplitude);
        printf("%s correlation %.4f over %u input samples, RMS %.8g, matched amplitude %.8g\n",
               probeNames[ch],correlation,result.observedSamples,
               sqrt(result.inputEnergy[ch]/result.observedSamples),amplitude);
        if (!ch && !result.probeWindows && !(correlation>=0.95)) referenceValid=0;
    }
    if (result.probeWindows) {
        unsigned checked=0, failed=0;
        double worst=1;
        for (unsigned i=0;i<result.probeCapacity;++i) {
            const struct ProbeWindow *w=&result.probeWindows[i];
            if (!w->samples) break;
            if (w->samples<511) break; // less than one complete reference period at stop
            double amplitude;
            double corr=probeCorrelation(result.pattern,w->folded,w->energy,w->samples,&amplitude);
            if (!(corr>=0.95)) {
                printf("VIRTUAL 1 window %u tick=%llu samples=%u correlation=%.4f amplitude=%.8g\n",
                       i+1,(unsigned long long)w->firstTick,w->samples,corr,amplitude);
                ++failed;
            }
            if (corr<worst) worst=corr;
            ++checked;
        }
        printf("VIRTUAL 1 windows checked=%u failed=%u minimum correlation=%.4f\n",checked,failed,worst);
        if (failed || checked<holdSeconds-1) referenceValid=0;
        free(result.probeWindows);
    }
    return !referenceValid || rateChanged || span<1.0 || (holdSeconds && span<holdSeconds-0.5) ||
        measured<0.98*rate || measured>1.02*rate || result.faults;
}
