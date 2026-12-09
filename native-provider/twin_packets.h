#pragma once
#include <stdint.h>
#include <IOKit/IOReturn.h>

// Nominal UA rate codes and the physical Twin clock entity's GET_RANGE bands.
static inline unsigned twin_nominal_hz(unsigned code)
{
    const unsigned rates[]={0,44100,48000,88200,96000,176400,192000};
    return code<7 ? rates[code] : 0;
}
static inline int twin_frequency_in_band(unsigned hz,unsigned measured)
{
    unsigned tolerance=hz<=48000 ? 100 : (hz<=96000 ? 200 : 400);
    return hz && measured>=hz-tolerance && measured<=hz+tolerance;
}
static inline int twin_valid_frequency(unsigned code,unsigned measured)
{
    return twin_frequency_in_band(twin_nominal_hz(code),measured);
}
// The Twin's descriptor strings name capture alternates 48k, 96k and 192k.
// Playback uses its second alternate for the 176.4/192 kHz pair.
static inline unsigned twin_stream_alt(unsigned code,int input)
{
    return input ? (code+1)/2 : (code>=5 ? 2 : 1);
}

// Only the initial queue uses nominal cadence. EP83 supplies every later count.
static inline unsigned twin_initial_frames(unsigned hz,unsigned microframe)
{
    return ((microframe+1)*hz)/8000-(microframe*hz)/8000;
}

// Each scheduled transfer covers one USB millisecond. Keep recovery within
// one native ring revolution so HAL can observe the real timestamp gap.
enum { twin_frame_lead = 16 };
static inline uint64_t twin_max_resume_gap(unsigned hz,unsigned ringFrames)
{
    return hz && ringFrames ? ((uint64_t)ringFrames * 1000 - 1) / hz : 0;
}
static inline uint64_t twin_resume_frame(uint64_t refused, uint64_t nextOutput,
                                         uint64_t current, unsigned hz, unsigned ringFrames)
{
    if (!refused || nextOutput != refused || !current || !hz ||
        current < refused-1) return 0;
    // EP83 can synchronously reject the next millisecond while the bus counter
    // still reads the preceding frame. Leave the normal lead beyond both.
    const uint64_t base=current>refused ? current : refused;
    if (base>UINT64_MAX-twin_frame_lead) return 0;
    uint64_t first=base+twin_frame_lead;
    uint64_t maxGap = twin_max_resume_gap(hz,ringFrames);
    return first - refused <= maxGap ? first : 0;
}

// SuperSpeed EP83 reports short packets as underruns. Its completed length,
// including zero, is the feedback in frames for EP03. Any other error stops I/O.
static inline int twin_capture_frames(IOReturn status, unsigned actual, unsigned inCapacity,
                                      unsigned inStride, unsigned outCapacity,unsigned outStride)
{
    if ((status && status != kIOReturnUnderrun) || !inStride || !outStride ||
        actual > inCapacity || actual % inStride) return -1;
    unsigned frames=actual/inStride;
    if (frames>outCapacity/outStride) return -1;
    return (int)frames;
}

static inline void twin_move_samples(int input, unsigned char *ringData, unsigned cursor, unsigned ringSize,
                        unsigned char *packet, unsigned frames, unsigned stride)
{
    unsigned first=frames < ringSize-cursor ? frames : ringSize-cursor;
    if (input) {
        __builtin_memcpy(ringData+cursor*stride,packet,first*stride);
        __builtin_memcpy(ringData,packet+first*stride,(frames-first)*stride);
    } else {
        __builtin_memcpy(packet,ringData+cursor*stride,first*stride);
        __builtin_memcpy(packet+first*stride,ringData,(frames-first)*stride);
    }
}


// UA keeps its full channel table across rate changes. USB omits inactive
// routes and compacts the remaining PCM slots in the alternate's wire order.
static inline void twin_route_samples(int input,unsigned char *ringData,unsigned cursor,unsigned ringSize,
                        unsigned char *packet,unsigned frames,unsigned stride,unsigned ringStride,const uint8_t *map)
{
    if (!map) {
        twin_move_samples(input,ringData,cursor,ringSize,packet,frames,stride);
        return;
    }
    for (unsigned f=0;f<frames;++f) {
        unsigned char *native=ringData+cursor*ringStride;
        if (input) __builtin_memset(native,0,ringStride);
        for (unsigned i=0;i<stride/4;++i) {
            unsigned char *slot=native+4*map[i];
            if (input) __builtin_memcpy(slot,packet+4*i,4);
            else __builtin_memcpy(packet+4*i,slot,4);
        }
        packet+=stride;
        if (++cursor==ringSize) cursor=0;
    }
}

// UAD2Usb.sys at 0x140001df0 consumes the first four little-endian words
// of the 32-byte vendor interrupt. The trailing words do not carry this ABI.
static inline int twin_audio_event(const void *packet, unsigned size, unsigned *event, unsigned *arg)
{
    uint32_t header[4];
    if (!packet || size != 32) return 0;
    __builtin_memcpy(header, packet, sizeof(header));
    if (header[0] != 0x044b464a || header[1] != 5 ||
        header[2] < 0x64 || header[2] > 0x68) return 0;
    *event = header[2];
    *arg = header[3];
    return 1;
}
