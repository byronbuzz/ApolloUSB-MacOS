#include "stock_transport.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

/* Test double of UA's Read() only. The production object links UA's method. */
void CDMADescriptor::Read(unsigned *out, unsigned offset, unsigned count)
{
    assert(offset <= wordCount() && count <= wordCount() - offset);
    const void *source = (command >> 31) ? payload : &command;
    std::memcpy(out, static_cast<const unsigned char *>(source) + offset * 4, count * 4);
}

static uint32_t le32(const uint8_t *p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

struct CaptureFrame {
    uint8_t route, sequence, words;
    std::vector<uint32_t> data;
};

static std::vector<CaptureFrame> frames(const char *path)
{
    FILE *f = std::fopen(path, "rb");
    assert(f);
    uint8_t fileHeader[9];
    assert(std::fread(fileHeader, 1, 9, f) == 9 && !std::memcmp(fileHeader,"APLO2",5));
    std::vector<CaptureFrame> result;
    for (unsigned i = 0; i < le32(fileHeader + 5); ++i) {
        uint8_t header[16], packet[1024];
        assert(std::fread(header, 1, sizeof(header), f) == sizeof(header));
        unsigned n = unsigned(header[14]) | (unsigned(header[15]) << 8);
        assert(header[6] == 0 && n >= 8 && n <= sizeof(packet));
        assert(std::fread(packet, 1, n, f) == n);
        assert(n == 4 + 4u * packet[0] && packet[3] == 0xdc && !(packet[1] & 15));
        CaptureFrame frame{packet[1],packet[2],packet[0],{}};
        for (unsigned j = 4; j < n; j += 4) frame.data.push_back(le32(packet + j));
        result.push_back(frame);
    }
    assert(std::fgetc(f) == EOF);
    std::fclose(f);
    return result;
}

struct ExpectedFrames {
    const std::vector<CaptureFrame>& source;
    size_t index, end;
};

static int compareFrame(void *opaque, const UsbCommandFrame& frame, size_t bytes)
{
    auto *q = static_cast<ExpectedFrames *>(opaque);
    assert(q->index < q->end);
    const auto& expected = q->source[q->index++];
    assert(frame.magic == 0xdc && frame.dsp == expected.route &&
           frame.count == expected.words && frame.sequence == expected.sequence);
    assert(bytes == 4u + 4u * frame.count);
    assert(!std::memcmp(frame.data, expected.data.data(), 4u * frame.count));
    return 0;
}

static void checkPartialWrite()
{
    struct Result { unsigned calls; } result{};
    uint32_t words[300]{};
    const uint32_t *payload = words;
    CDMADescriptor descriptor{};
    auto *bytes = reinterpret_cast<uint8_t *>(&descriptor);
    uint32_t command = 0x80000000u | 300u;
    std::memcpy(bytes + 8, &command, 4);
    std::memcpy(bytes + 0x48, &payload, sizeof(payload));
    auto send = [](void *context, const UsbCommandFrame& frame, size_t) -> int {
        auto& calls = static_cast<Result *>(context)->calls;
        ++calls;
        if (calls == 1) {
            assert(frame.sequence == 255 && frame.count == 255);
            return 0;
        }
        assert(calls == 2 && frame.sequence == 0 && frame.count == 45);
        return -1;
    };
    uint8_t sequence = 255;
    assert(sendDescriptorList(8, &descriptor, sequence, send, &result) != 0);
    assert(result.calls == 0 && sequence == 255);
    assert(sendDescriptorList(0, &descriptor, sequence, send, &result) == -1);
    assert(result.calls == 2 && sequence == 0);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    checkPartialWrite();
    auto capture = frames(argv[1]);
    assert(!capture.empty());
    unsigned commands = 0;
    uint8_t sequence = capture[0].sequence;
    for (size_t k = 0; k < capture.size();) {
        unsigned route = capture[k].route;
        std::vector<uint32_t> stream;
        size_t end = k;
        do {
            stream.insert(stream.end(), capture[end].data.begin(), capture[end].data.end());
            ++end;
        } while (end < capture.size() && capture[end].route == route && capture[end-1].words == 255);
        std::vector<CDMADescriptor> list;
        for (size_t pos = 0; pos < stream.size();) {
            unsigned len = stream[pos] & 0xffffu;
            assert(len && pos + len <= stream.size());
            list.emplace_back();
            auto *bytes = reinterpret_cast<uint8_t *>(&list.back());
            if (len <= 4) {
                std::memcpy(bytes + 8, &stream[pos], len * 4);
            } else {
                uint32_t control = 0x80000000u | len;
                const uint32_t *payload = &stream[pos];
                std::memcpy(bytes + 8, &control, sizeof(control));
                std::memcpy(bytes + 0x48, &payload, sizeof(payload));
            }
            pos += len;
            ++commands;
        }
        for (size_t i = 1; i < list.size(); ++i) {
            auto *next = &list[i];
            std::memcpy(reinterpret_cast<uint8_t *>(&list[i-1]) + 0x58, &next, sizeof(next));
        }
        ExpectedFrames expected{capture, k, end};
        assert(!sendDescriptorList(route >> 4, list.data(), sequence, compareFrame, &expected));
        assert(expected.index == end);
        k = end;
    }
    std::printf("Matched %zu USB frames from %u logical commands\n", capture.size(), commands);
}
