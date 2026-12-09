/* Standalone stereo VST2 test of original UA DSP effects. No AU host,
   Core Audio device, or direct USB access. Use a private plug-in copy. */
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct Effect Effect;
typedef intptr_t (*Dispatch)(Effect *, int32_t, int32_t, intptr_t, void *, float);
typedef void (*Process)(Effect *, float **, float **, int32_t);
struct Effect {
    int32_t magic;
    Dispatch dispatch;
    Process process;
    void (*setParameter)(Effect *, int32_t, float);
    float (*getParameter)(Effect *, int32_t);
    int32_t programs, parameters, inputs, outputs, flags;
    intptr_t reserved[2];
    int32_t latency, qualities[2];
    float ratio;
    void *object, *user;
    int32_t uid, version;
    Process replacing;
};
_Static_assert(offsetof(Effect, replacing) == 120, "VST2 LP64 ABI");
enum { blockSize = 256, sampleRate = 48000 };
typedef struct {
    double position, rate, nano, ppq, tempo, bar, cycleStart, cycleEnd;
    int32_t numerator, denominator, smpteOffset, smpteRate, nextClock, flags;
} TimeInfo;
static TimeInfo timeInfo = {.rate=sampleRate,.tempo=120,.numerator=4,.denominator=4,.flags=0x2402};

static intptr_t host(Effect *effect, int32_t op, int32_t index, intptr_t value, void *p, float f)
{
    (void)effect; (void)index; (void)value; (void)f;
    switch (op) {
        case 1: return 2400; // host VST version
        case 7: return (intptr_t)&timeInfo;
        case 16: return sampleRate;
        case 17: return blockSize;
        case 23: return 2; // realtime-style block callbacks
        case 32: case 33:
            if (p) strlcpy(p, "OCTO native test", 64);
            return 1;
        case 34: return 1;
        default: return 0;
    }
}

// The OCTO fits sixteen stereo Distressors. Leave room for the allocator
// to place additional instances on the Twin while both boards are online.
enum { maxInstances = 20 };
typedef struct {
    const char *path;
    Effect *e;
    int gain;
    double rms[3];
} Instance;

static void closeEffect(Instance *track)
{
    if (!track->e) return;
    Effect *e = track->e;
    e->dispatch(e, 72, 0, 0, NULL, 0);
    e->dispatch(e, 12, 0, 0, NULL, 0);
    e->dispatch(e, 1, 0, 0, NULL, 0);
    track->e = NULL;
}

static int openEffect(Instance *track)
{
    NSBundle *bundle = [NSBundle bundleWithPath:[NSString stringWithUTF8String:track->path]];
    NSError *error = nil;
    if (![bundle loadAndReturnError:&error]) {
        NSLog(@"Cannot open DSP bundle: %@", error);
        return 0;
    }
    void *module = dlopen(bundle.executablePath.fileSystemRepresentation, RTLD_NOLOAD | RTLD_NOW);
    Effect *(*create)(Dispatch) = module ? dlsym(module, "VSTPluginMain") : NULL;
    Effect *e = create ? create(host) : NULL;
    if (!e || e->magic != 0x56737450 || !e->dispatch) return 0;
    e->dispatch(e, 0, 0, 0, NULL, 0);
    int gain = -1;
    for (int i = 0; i < e->parameters; ++i) {
        char name[64] = {0};
        e->dispatch(e, 8, i, 0, name, 0);
        if (!strcasecmp(name, "Output") || !strcasecmp(name, "Gain") || !strcasecmp(name, "Output Gain")) {
            gain = i;
            break;
        }
    }
    if (gain < 0 || !e->replacing || !e->setParameter || e->inputs != 2 || e->outputs != 2) {
        fprintf(stderr, "%s: stereo render or gain unavailable\n", track->path);
        e->dispatch(e, 1, 0, 0, NULL, 0);
        return 0;
    }
    e->dispatch(e, 10, 0, 0, NULL, sampleRate);
    e->dispatch(e, 11, 0, blockSize, NULL, 0);
    e->dispatch(e, 12, 0, 1, NULL, 0);
    e->dispatch(e, 71, 0, 0, NULL, 0);
    track->gain = gain;
    track->e = e;
    printf("Opened %s, latency %d\n", bundle.bundlePath.lastPathComponent.UTF8String, e->latency);
    return 1;
}

static void render(Instance *tracks, int count, int phase)
{
    const unsigned blocks = 96, settle = 64;
    double energy[maxInstances] = {0};
    for (int j = 0; j < count; ++j) {
        // Adjacent instances move in opposite directions to expose shared controls.
        float gain = ((phase == 1) != (j % 2 != 0)) ? 0.65f : 0.45f;
        tracks[j].e->setParameter(tracks[j].e, tracks[j].gain, gain);
    }
    for (unsigned block = 0; block < blocks; ++block) {
        for (int j = 0; j < count; ++j) {
            float in[2][blockSize], out[2][blockSize] = {0};
            float *ins[] = {in[0], in[1]}, *outs[] = {out[0], out[1]};
            for (unsigned i = 0; i < blockSize; ++i) {
                double t = 2 * M_PI * (block * blockSize + i) / sampleRate;
                in[0][i] = 0.145f * sin(t * (1237 + j * 61));
                in[1][i] = 0.095f * sin(t * (739 + j * 43));
            }
            tracks[j].e->replacing(tracks[j].e, ins, outs, blockSize);
            if (block >= settle)
                for (int ch = 0; ch < 2; ++ch)
                    for (unsigned i = 0; i < blockSize; ++i)
                        energy[j] += (double)out[ch][i] * out[ch][i];
        }
        timeInfo.position += blockSize;
        usleep(5333);
    }
    for (int j = 0; j < count; ++j)
        tracks[j].rms[phase] = sqrt(energy[j] / (2 * blockSize * (blocks - settle)));
}

int main(int argc, char **argv)
{
    int count = argc - 1;
    if (count < 1 || count > maxInstances) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        [NSApplication sharedApplication];
        Instance tracks[maxInstances] = {0};
        int ok = 1;
        for (int j = 0; j < count && ok; ++j) {
            tracks[j].path = argv[j + 1];
            ok = openEffect(&tracks[j]);
        }
        if (ok) {
            render(tracks, count, 0);
            render(tracks, count, 1);
            if (count > 1) {
                // Reallocate while the other instances continue owning their DSP resources.
                closeEffect(&tracks[0]);
                ok = openEffect(&tracks[0]);
            }
            if (ok) {
                render(tracks, count, 2);
                for (int j = 0; j < count; ++j) {
                    const double *r = tracks[j].rms;
                    double louder = j % 2 ? r[0] : r[1], quieter = j % 2 ? r[1] : r[0];
                    int passed = quieter > 0 && isfinite(louder) && louder > 1.1 * quieter &&
                                 fabs(r[2] / r[0] - 1) < 0.05;
                    printf("Instance %d RMS %.8f %.8f %.8f %s\n", j, r[0], r[1], r[2],
                           passed ? "passed" : "failed");
                    ok &= passed;
                }
            }
        }
        for (int j = count - 1; j >= 0; --j) closeEffect(&tracks[j]);
        return ok ? 0 : 1;
    }
}
