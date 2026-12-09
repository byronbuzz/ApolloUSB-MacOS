#include "stock_transport.hpp"

UsbCommandBuilder::UsbCommandBuilder(unsigned index, uint8_t sequence)
    : current{}, validDsp(index < 8)
{
    current.dsp = static_cast<uint8_t>(index << 4);
    current.sequence = sequence;
    current.magic = 0xdc;
}

unsigned UsbCommandBuilder::append(CDMADescriptor& descriptor, unsigned offset)
{
    if (!validDsp || !descriptor.readable() || offset >= descriptor.wordCount()) return 0;
    unsigned remaining = descriptor.wordCount() - offset;
    unsigned available = 255u - current.count;
    unsigned count = remaining < available ? remaining : available;
    if (count) {
        descriptor.Read(current.data + current.count, offset, count);
        current.count = static_cast<uint8_t>(current.count + count);
    }
    return count;
}

int sendDescriptorList(unsigned index, CDMADescriptor *first, uint8_t& sequence,
                       SendUsbFrame send, void *context)
{
    if (index >= 8 || !first || !send) return -8;
    // Reject malformed lists before emitting any part of the batch.
    for (auto *d = first; d; d = d->next())
        if (!d->readable()) return -8;
    unsigned offset = 0;
    while (first) {
        UsbCommandBuilder frame(index, sequence);
        while (first && frame.frame().count < 255) {
            offset += frame.append(*first, offset);
            if (offset == first->wordCount()) {
                first = first->next();
                offset = 0;
            }
        }
        int rc = send(context, frame.frame(), frame.bytes());
        if (rc) return rc;
        ++sequence;
    }
    return 0;
}
