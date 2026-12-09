#include "stock_transport.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

class CMacSpinLock {
public:
    void Acquire(void *);
    void Release(void *);
    bool held = false;
};
void CMacSpinLock::Acquire(void *) { assert(!held); held = true; }
void CMacSpinLock::Release(void *) { assert(held); held = false; }

struct TestDescriptor {
    CDMADescriptor d{};
    CMacSpinLock lock;
    std::vector<uint32_t> data;
    unsigned refs = 1, completions = 0;
    explicit TestDescriptor(unsigned count = 2) : data(count + 2, 0xacacacac) {
        d.command = 0x80000000u | count;
        d.payload = data.data() + 1;
        d.callbackLock = &lock;
        d.callbackContext = this;
        d.callbackArgument = 123;
        d.callback = [](void *p, unsigned n) {
            auto *t = static_cast<TestDescriptor *>(p);
            assert(n == 123 && t->refs == 2 && t->lock.held && !t->completions);
            ++t->completions;
        };
    }
    TestDescriptor(const TestDescriptor&) = delete;
    void chain(TestDescriptor& next) { d.nextInList = &next.d; }
    ~TestDescriptor() {
        assert(refs == 1 && !lock.held);
        assert(data.front() == 0xacacacac && data.back() == 0xacacacac);
    }
};
int CDMADescriptor::AddRef() { return ++reinterpret_cast<TestDescriptor *>(this)->refs; }
int CDMADescriptor::RemoveRef() { return --reinterpret_cast<TestDescriptor *>(this)->refs; }

void CDMADescriptor::Read(unsigned *out, unsigned offset, unsigned count)
{
    assert(offset + count <= wordCount());
    __builtin_memcpy(out, static_cast<uint32_t *>(payload) + offset, count * sizeof(*out));
}

static void checkTransmitRetirement()
{
    TestDescriptor a(4), b(300), c(2);
    a.chain(b);
    UsbDescriptorQueue posted, active;
    unsigned held = 0;
    posted.countRetained(held);
    assert(posted.append(nullptr) && held == 0);
    assert(posted.append(&a.d));
    active.takeFrom(posted);
    assert(!posted.append(&b.d) && posted.empty() && b.refs == 2 && held == 2);
    assert(posted.append(&c.d));
    active.takeFrom(posted);
    uint8_t sequence = 255;
    unsigned offset = 0;
    auto send = [](void *, const UsbCommandFrame& f, size_t bytes) -> int {
        assert(f.magic == 0xdc && f.dsp == 0x70 && bytes == 4u + 4u*f.count);
        return f.sequence == 255 ? 0 : -6;
    };
    assert(!active.sendFrame(7, sequence, offset, send, nullptr));
    assert(held == 2);
    assert(sequence == 0 && offset == 251 && a.completions == 1 && !b.completions);
    assert(active.sendFrame(7, sequence, offset, send, nullptr) == -6);
    active.cancel();
    assert(held == 0);
    assert(offset == 251 && !b.completions && !c.completions);
}

static void checkUsbStartup(const char *capture, unsigned cores)
{
    // Native _connectToDsps submits core 0 first, then 1..7, then a
    // date descriptor on core 0. Compare the actual wire output to Windows.
    std::ifstream file(capture, std::ios::binary);
    char fileHeader[9];
    assert(file.read(fileHeader, sizeof(fileHeader)) && !memcmp(fileHeader, "APLO2", 5));
    std::vector<UsbCommandFrame> expected(cores);
    for (auto& f : expected) {
        uint8_t record[16];
        assert(file.read(reinterpret_cast<char *>(record), sizeof(record)));
        unsigned size = record[14] | (unsigned(record[15]) << 8);
        assert(record[6] == 0 && size <= sizeof(f) && size >= 12);
        assert(file.read(reinterpret_cast<char *>(&f), size) && size == 4u + 4u * f.count);
    }
    for (unsigned mode = 0; mode < 3; ++mode) {
        TestDescriptor connects[8];
        TestDescriptor date(2);
        UsbDescriptorQueue routes[8];
        for (unsigned i = 0; i < cores; ++i) {
            connects[i].data[1] = 0x00230002;
            connects[i].data[2] = mode == 1 && i + 1 == cores ? 0 : 1;
            assert(routes[i].append(&connects[i].d));
        }
        date.data[1] = 0x00100002;
        date.data[2] = expected.back().data[3]; // freeze only the clock input
        assert(routes[0].append(&date.d));
        struct Result { const std::vector<UsbCommandFrame>& frames; unsigned calls, mode; };
        Result result{expected, 0, mode};
        auto compare = [](void *p, const UsbCommandFrame& f, size_t bytes) -> int {
            auto& r = *static_cast<Result *>(p);
            assert(r.calls < r.frames.size() && bytes == 4u + 4u * r.frames[r.calls].count);
            assert(!memcmp(&f, &r.frames[r.calls++], bytes));
            return r.mode == 2 && r.calls == 2 ? -6 : 0;
        };
        uint8_t sequence = 0;
        int rc = sendUsbStartup(routes, cores, sequence, compare, &result);
        assert(rc == (mode == 1 ? -8 : mode == 2 ? -6 : 0));
        assert(sequence == (mode == 1 ? 0 : mode == 2 ? 1u : cores));
        assert(result.calls == (mode == 1 ? 0u : mode == 2 ? 2u : cores));
        for (auto& q : routes) q.cancel();
    }
    printf("Matched %u captured startup frames, including rejection and transfer failure\n", cores);
}

static uint32_t header(unsigned route, unsigned seq, unsigned count)
{
    return 0xdd000000u | (seq << 16) | (route << 12) | count;
}

// No recorded payloads. Original frame sizes, sequence, routing and DSP record headers.
static void replay(const std::vector<uint32_t>& wire, const std::vector<uint32_t>& payload)
{
    assert(!payload.empty());
    TestDescriptor first(3), rest(static_cast<unsigned>(payload.size() - 3)), fence(0);
    first.chain(fence);
    fence.chain(rest);
    UsbReplies replies(8);
    assert(!replies.post(0, &first.d));
    for (size_t n = 0; n < wire.size();) {
        size_t count = std::min<size_t>(37, wire.size() - n);
        assert(!replies.accept(wire.data()+n, count));
        n += count;
    }
    assert(first.completions && fence.completions && rest.completions);
    assert(std::equal(first.data.begin()+1, first.data.end()-1, payload.begin()));
    assert(std::equal(rest.data.begin()+1, rest.data.end()-1, payload.begin()+3));
}

// A completed read and its trailing fence share a route. The other DSP
// remains independently owned until its own data arrives or it is canceled.
static void checkTrailingFence()
{
    for (bool cancel : {false, true}) {
        TestDescriptor data(2), fence(0), other(2);
        data.chain(fence);
        UsbReplies replies(8);
        assert(!replies.post(1, &data.d) && !replies.post(3, &other.d));
        uint32_t prefix[] = {header(1, 19, 2), 0x800d0002};
        assert(!replies.accept(prefix, 2));
        assert(!data.completions && !fence.completions);
        if (!cancel) {
            uint32_t value = 17;
            assert(!replies.accept(&value, 1));
            assert(data.completions == 1 && fence.completions == 1);
        }
        assert(!other.completions && other.refs == 2);
        replies.cancel();
        assert(!replies.pending() && !replies.expectsData());
        assert(fence.refs == 1 && data.refs == 1 && other.refs == 1);
        if (cancel) assert(!data.completions && !fence.completions);
    }
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    checkUsbStartup(argv[2], 8);
    checkUsbStartup(argv[3], 2);
    checkTransmitRetirement();
    checkTrailingFence();
    std::ifstream file(argv[1]);
    assert(file.good());
    std::string line;
    std::vector<uint32_t> wire, payload;
    unsigned remaining = 0, frames = 0, records = 0;
    while (std::getline(file, line)) {
        if (line == "epoch") {
            assert(!remaining);
            replay(wire, payload);
            wire.clear();
            payload.clear();
            continue;
        }
        std::istringstream row(line);
        unsigned seq, route, count;
        assert(row >> seq >> route >> count);
        wire.push_back(header(route, seq, count));
        for (unsigned i = 0; i < count; ++i) {
            uint32_t value = static_cast<uint32_t>(payload.size());
            if (!remaining) {
                assert(row >> std::hex >> value);
                remaining = value & 0xffff;
                assert(remaining);
                ++records;
            }
            payload.push_back(value);
            wire.push_back(value);
            --remaining;
        }
        ++frames;
    }
    assert(file.eof() && wire.empty() && frames == 146 && records == 229);
    // An underrun, invalid record, disconnect or sequence gap never invokes
    // success for a partially filled destination.
    for (unsigned mode = 0; mode < 4; ++mode) {
        TestDescriptor a(4), b(2);
        UsbReplies rx(8);
        assert(!rx.post(0, &a.d) && !rx.post(7, &b.d));
        uint32_t start[] = {header(0, 255, 2), 0x80070004, 2,
                            header(7, 0, 2), 0x800d0002, 99};
        assert(!rx.accept(start, 6));
        assert(!a.completions && b.completions == 1);
        if (mode == 0) rx.cancel();
        if (mode == 1) {
            uint32_t gap = header(0, 2, 2);
            assert(rx.accept(&gap, 1));
        }
        if (mode == 2 || mode == 3) {
            uint32_t unexpected[] = {header(mode == 2 ? 7 : 8, 1, 1), 0x80010001};
            assert(rx.accept(unexpected, 2));
        }
        assert(a.refs == 1 && !a.completions && b.refs == 1);
    }
    // Twin rejects an OCTO-only route even if the shared queue array has space.
    TestDescriptor twinPending(2);
    UsbReplies twin(0);
    assert(twin.configure(2) && !twin.configure(8) && !twin.post(1, &twinPending.d));
    uint32_t wrongRoute[] = {header(2, 0, 2), 0x800d0002, 0};
    assert(twin.accept(wrongRoute, 3) && !twinPending.completions && twinPending.refs == 1);
    TestDescriptor bad(1);
    UsbReplies rx(8);
    uint32_t invalid[] = {header(0, 1, 1), 0x80010000};
    assert(!rx.post(0, &bad.d) && rx.accept(invalid, 2));
    assert(!bad.completions);
    std::printf("Verified %u captured RX frame layouts, %u records, scatter, cancellation and per-DSP routing\n", frames, records);
}
