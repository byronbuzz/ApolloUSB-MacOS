#include "twin_audio.hpp"
#include "twin_packets.h"

// UA Armstrong route identifiers. Resolve each by the actual UAC channel string.
// The USB S/PDIF and ADAT ranges occupy different slots from the PCIe Twin.
struct NamedRoute { const char *name; unsigned id; };
static const NamedRoute routes[] = {
    {"MIC/LINE/HIZ 1",1}, {"MIC/LINE 2",2}, {"MON L",0x901}, {"MON R",0x902},
    {"LINE 3",0xa03}, {"LINE 4",0xa04}, {"HP L",0xa01}, {"HP R",0xa02},
    {"VIRTUAL 1",0x701}, {"VIRTUAL 2",0x702}, {"VIRTUAL 3",0x703}, {"VIRTUAL 4",0x704},
    {"S/PDIF L",0x501}, {"S/PDIF R",0x502},
    {"ADAT 1",0x401}, {"ADAT 2",0x402}, {"ADAT 3",0x403}, {"ADAT 4",0x404},
    {"ADAT 5",0x405}, {"ADAT 6",0x406}, {"ADAT 7",0x407}, {"ADAT 8",0x408},
    {"AUX1 L",0x201}, {"AUX1 R",0x202}, {"AUX2 L",0x203}, {"AUX2 R",0x204}
};

const UAD2ChannelInfo *TwinAudioCatalog::channel(unsigned dir, unsigned i) const
{
    if (dir > capture || i >= count[dir]) return nullptr;
    return dir == playback ? &play[i] : &record[i];
}

int TwinAudioCatalog::read(TwinRead request, void *ctx, const uint8_t *cfg,
                           unsigned remaining, uint64_t hardwareId,unsigned layoutRate)
{
    hwid = 0;
    uint32_t words[9] = {};
    if (!request || !hardwareId || !cfg || remaining < 9 || cfg[1] != 2 ||
        unsigned(cfg[2] | cfg[3] << 8) != remaining ||
        request(ctx,0xc1,6,0,0,words,sizeof(words)) != sizeof(words) ||
        words[0] != 0x2a2b4b4a || !words[3] || words[3] > 16 ||
        !words[4] || words[4] > 22 || !words[5] || words[5] > 10 ||
        (words[1] > 6 && !(words[1] == 10 && words[2] == 48000))) return -28;
    rate = words[1];
    measuredHz = words[2];
    if (!layoutRate) layoutRate=twin_nominal_hz(rate) ? rate : 2;
    count[playback] = words[5];
    count[capture] = words[4];
    clockCount = words[3];
    for (unsigned i = 0; i < clockCount; ++i) {
        struct { uint32_t magic; UAD2ClockSourceInfo entry; } reply{};
        if (request(ctx,0xc1,8,static_cast<uint16_t>(i),0,&reply,sizeof(reply)) != sizeof(reply) ||
            reply.magic != 0x3b3c4b4a || reply.entry.index != i || reply.entry.code > 15)
            return -28;
        clocks[i] = {i,reply.entry.code,{}};
        unsigned j = 0;
        while (j < 31 && reply.entry.name[j]) { clocks[i].name[j]=reply.entry.name[j]; ++j; }
    }
    unsigned first[2]{}, iface = 0, alt = 0;
    bool selected = false, formatOK = false, endpointOK = false, audioControl = false;
    streamClockIndex = 0;
    formats[0] = formats[1] = {};
    while (remaining) {
        if (remaining < 2 || cfg[0] < 2 || cfg[0] > remaining) return -28;
        if (cfg[1] == 4) {
            if (cfg[0] < 9) return -28;
            iface = cfg[5] == 1 && cfg[6] == 2 ? cfg[2] : 0;
            audioControl = cfg[2] == 1 && cfg[3] == 0 && cfg[5] == 1 && cfg[6] == 1 && cfg[7] == 0x20;
            alt = cfg[3];
            selected = formatOK = endpointOK = false;
        } else if (audioControl && cfg[1] == 0x24 && cfg[0] == 8 && cfg[2] == 0x0a &&
                   cfg[3] == 0x80 && (cfg[5] & 3) == 3) {
            // Both Twin streaming terminals reference this writable UAC2 clock.
            streamClockIndex = static_cast<uint16_t>((cfg[3] << 8) | 1);
        } else if ((iface == 2 || iface == 3) && alt && cfg[1] == 0x24 &&
                   cfg[0] == 16 && cfg[2] == 1) {
            unsigned dir = iface == 2 ? playback : capture;
            if (alt == twin_stream_alt(layoutRate,dir==capture)) {
                if (!cfg[10] || cfg[10]>count[dir]) return -28;
                count[dir]=cfg[10];
                if (first[dir] || !cfg[15] || cfg[15] + count[dir] > 256) return -28;
                if (cfg[5] != 1 || cfg[6] != 1 || cfg[7] || cfg[8] || cfg[9]) return -28;
                first[dir] = cfg[15];
                formats[dir].interfaceNumber = static_cast<uint8_t>(iface);
                formats[dir].alternate = static_cast<uint8_t>(alt);
                selected = true;
            }
        }
        if (selected) {
            auto& format = formats[iface == 2 ? playback : capture];
            if (cfg[1] == 0x24 && cfg[0] >= 3 && cfg[2] == 2) {
                if (cfg[0] != 6 || cfg[3] != 1 || cfg[4] != 4 || cfg[5] != 24) return -28;
                formatOK = true;
            } else if (cfg[1] == 5) {
                if (!formatOK || cfg[0] < 7 || cfg[2] != (iface == 2 ? 3 : 0x83) ||
                    cfg[3] != (iface == 2 ? 5 : 0x25) || cfg[6] != 1) return -28;
                format.endpoint = cfg[2];
                endpointOK = true;
            } else if (cfg[1] == 0x30) {
                if (!endpointOK || cfg[0] < 6) return -28;
                format.intervalBytes = static_cast<uint16_t>(cfg[4] | (cfg[5] << 8));
                if (!format.intervalBytes) return -28;
            }
        }
        remaining -= cfg[0];
        cfg += cfg[0];
    }
    if (!formats[0].intervalBytes || !formats[1].intervalBytes) return -28;
    uint8_t desc[66]{};
    int size = request(ctx,0x80,6,0x0300,0,desc,sizeof(desc));
    if (size < 4 || size > int(sizeof(desc)) || desc[0] != size || desc[1] != 3) return -28;
    uint16_t language = static_cast<uint16_t>(desc[2] | (desc[3] << 8));
    for (unsigned dir = 0; dir < 2; ++dir) {
        auto *entries = dir == playback ? play : record;
        for (unsigned i = 0; i < count[dir]; ++i) {
            auto& entry = entries[i];
            entry = {dir,i,0,0,{}};
            size = request(ctx,0x80,6,static_cast<uint16_t>(0x300 + first[dir] + i),language,desc,sizeof(desc));
            if (size < 4 || size > 64 || size % 2 || desc[0] != size || desc[1] != 3) return -28;
            for (int j = 2; j < size; j += 2) {
                if (desc[j+1] || desc[j] < 32 || desc[j] > 126) return -28;
                entry.name[j/2-1] = static_cast<char>(desc[j]);
            }
            for (const auto& route : routes) {
                if (!__builtin_strcmp(route.name,entry.name)) { entry.id = route.id; break; }
            }
            if (!entry.id) return -28;
            for (unsigned j = 0; j < i; ++j) if (entries[j].id == entry.id) return -28;
            entry.group = entry.id >> 8;
        }
    }
    hwid = hardwareId;
    return 0;
}

bool TwinAudioCatalog::mapRingChannels(const TwinAudioCatalog& native)
{
    for (unsigned d=0;d<2;++d) for (unsigned i=0;i<count[d];++i) {
        unsigned n=0;
        while (n<native.count[d] && native.channel(d,n)->id!=channel(d,i)->id) ++n;
        if (n==native.count[d]) return false;
        ringChannel[d][i]=static_cast<uint8_t>(n);
    }
    return true;
}

int twin_set_stream_frequency(TwinRead transfer, void *context, uint16_t clockIndex, unsigned hz)
{
    if (!transfer || !clockIndex || !hz) return -28;
    uint32_t frequency = hz;
    if (transfer(context,0x21,1,0x0100,clockIndex,&frequency,sizeof(frequency)) != sizeof(frequency))
        return -92;
    frequency = 0;
    if (transfer(context,0xa1,1,0x0100,clockIndex,&frequency,sizeof(frequency)) != sizeof(frequency) ||
        !twin_frequency_in_band(hz,frequency)) return -92;
    return 0;
}

int TwinAudioCatalog::readClockStatus(TwinRead transfer,void *ctx,unsigned& nominalCode,unsigned& measured) const
{
    uint32_t words[9]{};
    if (!transfer || !hwid || transfer(ctx,0xc1,6,0,0,words,sizeof(words))!=sizeof(words) ||
        words[0]!=0x2a2b4b4a || words[3]!=clockCount ||
        words[4]!=count[capture] || words[5]!=count[playback]) return -92;
    nominalCode=words[1];
    measured=words[2];
    return 0;
}

// The cold Twin can report code 10 with a measured 48 kHz. Only code 2
// confirms the configured 48 kHz rate to the native audio engine.
int TwinAudioCatalog::configureClock(TwinRead transfer, void *ctx, void (*waitForClock)(),
                                     unsigned newRate,unsigned newSource,bool writeRate,bool writeSource)
{
    if (!transfer || !waitForClock || !hwid)
        return -28;
    bool available = false;
    for (unsigned i = 0; i < clockCount; ++i)
        if (clocks[i].code == newSource) available = true;
    if (!available || !twin_nominal_hz(newRate)) return -10;
    // The initial descriptor scan can see code 2 before the cold Twin switches
    // to code 10. Validate the live topology and program the nominal rate once.
    uint32_t live[9]{};
    if (transfer(ctx,0xc1,6,0,0,live,sizeof(live)) != sizeof(live) ||
        live[0] != 0x2a2b4b4a || live[3] != clockCount ||
        live[4] != 22 || live[5] != 10) return -92;
    bool cold=(live[1]==0 && (live[2]==0 || live[2]==48000)) || (live[1]==10 && live[2]==48000);
    // An external master can already be at the requested rate while the
    // board's previous nominal code still describes the other rate.
    bool atRequestedRate=twin_nominal_hz(live[1]) && twin_valid_frequency(newRate,live[2]);
    if (!cold && !atRequestedRate && !twin_valid_frequency(live[1],live[2])) return -10;
    if (writeRate || live[1]!=newRate) {
        int result=transfer(ctx,0x41,5,static_cast<uint16_t>(newRate),0,nullptr,0);
        if (result && result!=twinRateWriteTimedOut) return -92;
    }
    if (writeSource && transfer(ctx,0x41,7,static_cast<uint16_t>(newSource),0,nullptr,0)) return -92;
    for (unsigned poll = 0; poll <= 20; ++poll) {
        uint32_t words[9]{};
        if (transfer(ctx,0xc1,6,0,0,words,sizeof(words)) != sizeof(words) ||
            words[0] != 0x2a2b4b4a || words[3] != clockCount ||
            words[4] != live[4] || words[5] != live[5]) return -92;
        if (words[1] == newRate && twin_valid_frequency(newRate,words[2])) {
            rate = words[1];
            measuredHz = words[2];
            return 0;
        }
        if (words[1] > 6 && words[1] != 10) return -10;
        if (poll < 20) waitForClock();
    }
    return -92;
}

int TwinAudioExtension::GetAudioDeviceInfo(UAD2AudioDeviceInfo *out)
{
    if (!out) return -28;
    *out = {};
    if (!IsConnected()) return -92;
    out->hwid = catalog.hwid;
    out->clocks = catalog.clockCount;
    out->source = source;
    out->lockState = 2; // unknown until a lock indication arrives
    out->rate = catalog.rate;
    out->inputs = catalog.count[capture];
    out->outputs = catalog.count[playback];
    out->units = 1;
    out->members[0] = catalog.hwid;
    return 0;
}

int TwinAudioExtension::GetClockSourceInfo(unsigned index, UAD2ClockSourceInfo *out)
{
    if (!out || index >= catalog.clockCount) return -28;
    if (!IsConnected()) return -92;
    *out = catalog.clocks[index];
    return 0;
}

int TwinAudioExtension::GetChannelInfo(UAD2AudioDirection dir, unsigned index, UAD2ChannelInfo *out)
{
    const auto *entry = catalog.channel(dir, index);
    if (!out || !entry) return -28;
    if (!IsConnected()) return -92;
    *out = *entry;
    return 0;
}

int TwinAudioExtension::FindIndexForChannelID(UAD2AudioDirection dir, unsigned id)
{
    if (dir > capture || !IsConnected()) return -1;
    for (unsigned i = 0; i < catalog.count[dir]; ++i)
        if (catalog.channel(dir, i)->id == id) return static_cast<int>(i);
    return -1;
}

int TwinMixerSnapshot::read(TwinRead request, void *ctx)
{
    uint32_t next[40]{};
    if (!request || request(ctx, 0xc1, 0x10, 0, 0, next, sizeof(next)) != sizeof(next)) return -92;
    unsigned check = 0;
    for (unsigned i = 0; i < 38; ++i) check ^= next[i];
    if (check != next[38] || ~check != next[39]) return -28;
    __builtin_memcpy(words, next, sizeof(words));
    return 0;
}

unsigned TwinMixerSnapshot::lockState() const
{
    if (!(words[6] & (1u << 30))) return 2;
    return (words[6] & (1u << 31)) ? 0 : 1;
}

int TwinMixerMailbox::flush(TwinRead transfer,void *context,void (*waitForAck)())
{
    if (!transfer || uncertain) return -92;
    bool pending=false;
    for (auto m:masks) if (m) pending=true;
    if (!pending) return 0;
    unsigned acknowledged=0;
    unsigned written=0;
    if (transfer(context,0xc1,4,0x602,0,&written,4)!=4) return -92;
    if (written!=seq) { uncertain=true; return -92; }
    // The Windows immediate setter waits up to five 40 ms intervals. An
    // outstanding acknowledgement leaves the cached values for GetReadback.
    for (unsigned attempt=0;attempt<5;++attempt) {
        if (transfer(context,0xc1,4,0x603,0,&acknowledged,4)!=4) return -92;
        if (acknowledged==seq) break;
        if (!waitForAck) return 0;
        waitForAck();
    }
    if (acknowledged!=seq) return 0;
    const unsigned first[]={0,16,32,38};
    const uint16_t address[]={0x62d,0x64f,0x670};
    bool dirty[3]{};
    for (unsigned g=0;g<3;++g) {
        unsigned words[32]{};
        for (unsigned i=first[g];i<first[g+1];++i) {
            if (!masks[i]) continue;
            dirty[g]=true;
            const unsigned off=2*(i-first[g]);
            words[off]=(masks[i]<<16)|(values[i]&0xffff);
            words[off+1]=(masks[i]&0xffff0000)|(values[i]>>16);
        }
        if ((dirty[g] || clearGroup[g]) &&
            transfer(context,0x41,3,address[g],0,words,8*(first[g+1]-first[g]))!=static_cast<int>(8*(first[g+1]-first[g]))) {
            uncertain=true; return -92;
        }
    }
    unsigned next=seq+1;
    if (transfer(context,0x41,3,0x602,0,&next,4)!=4) { uncertain=true; return -92; }
    seq=next;
    __builtin_memset(masks,0,sizeof(masks));
    __builtin_memcpy(clearGroup,dirty,sizeof(dirty));
    return 0;
}
int TwinMixerMailbox::set(unsigned index,unsigned value,unsigned mask)
{
    if (index>=38) return -8;
    if (uncertain) return -92;
    values[index]=(values[index]&~mask)|(value&mask);
    masks[index]|=mask;
    return 0;
}
