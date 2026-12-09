// Drive the standalone HAL observer's actual callback with in-memory audio.
#define main native_duplex_client_main
#include "twin_native_duplex.c"
#undef main
#include <assert.h>

int main(void)
{
    enum { quantum=256, channels=5, window=8192 };
    struct ProbeWindow windows[3]={0};
    struct Result result={.inputs=channels, .outputs=channels, .probeVirtual=1,
                          .probeWindows=windows, .probeRate=window, .probeCapacity=3};
    fillProbePattern(result.pattern);
    float record[quantum*channels]={0}, play[quantum*channels]={0};
    AudioBufferList in={1,{{channels,sizeof(record),record}}};
    AudioBufferList out={1,{{channels,sizeof(play),play}}};
    for (unsigned frame=0;frame<4*window;frame+=quantum) {
        // The first window is the client's startup exclusion. The others
        // contain the reference, silence with advancing callbacks, then the
        // reference at a different lag. Sample time jumps at both transitions.
        for (unsigned i=0;i<quantum;++i) {
            unsigned lag=frame>=3*window ? 71 : 19;
            float sample=result.pattern[(frame+i+lag)%511]/16384.f;
            record[i*channels+4]=(frame/window==2) ? 0 : sample;
        }
        AudioTimeStamp t={.mSampleTime=frame+(frame>=2*window ? quantum : 0)+(frame>=3*window ? quantum : 0),
                          .mFlags=kAudioTimeStampSampleTimeValid};
        duplex(0,&t,&in,&t,&out,&t,&result);
    }
    assert(result.discontinuities==2 && result.faults==2);
    assert(result.gaps[0].before.input.mSampleTime==2*window-quantum);
    assert(result.gaps[0].after.input.mSampleTime==2*window+quantum);
    assert(result.gaps[1].before.output.mSampleTime==3*window);
    assert(result.gaps[1].after.output.mSampleTime==3*window+2*quantum);
    assert(result.observedSamples==3*window);
    for (unsigned i=0;i<3;++i) {
        assert(windows[i].samples==window);
        double amplitude;
        double corr=probeCorrelation(result.pattern,windows[i].folded,windows[i].energy,
                                     windows[i].samples,&amplitude);
        if (i==1) assert(corr==0 && amplitude==0);
        else assert(corr>0.999 && fabs(amplitude-1./16384)<1e-10);
    }
    puts("Verified signal, silence during continued callbacks, and signal after a timeline gap");
    return 0;
}
