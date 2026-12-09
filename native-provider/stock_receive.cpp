#include "stock_transport.hpp"

// CUAOS::CreateSpinLock returns CMacSpinLock on the pinned platform.
// Use the descriptor's own callback lock just as the stock completion does.
class CMacSpinLock {
public:
    void Acquire(void *);
    void Release(void *);
};

void CDMADescriptor::finish(bool delivered)
{
    if (!callbackLock) {
        __atomic_store_n(&nextInQueue, static_cast<CDMADescriptor *>(nullptr), __ATOMIC_RELEASE);
        RemoveRef();
        return;
    }
    callbackLock->Acquire(nullptr);
    if (callback && delivered) callback(callbackContext, callbackArgument);
    callback = nullptr;
    callbackContext = nullptr;
    callbackArgument = 0;
    __atomic_store_n(&nextInQueue, static_cast<CDMADescriptor *>(nullptr), __ATOMIC_RELEASE);
    callbackLock->Release(nullptr);
    RemoveRef();
}

bool UsbDescriptorQueue::append(CDMADescriptor *list)
{
    for (; list; list = list->nextInList) {
        // Factory 0x1f150 initializes this transport link. The self link
        // marks even the tail as owned across submission and worker queues.
        CDMADescriptor *available = nullptr;
        if (!__atomic_compare_exchange_n(&list->nextInQueue, &available, list, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return false;
        list->AddRef();
        if (retained) __atomic_fetch_add(retained, 1u, __ATOMIC_RELAXED);
        if (tail) __atomic_store_n(&tail->nextInQueue, list, __ATOMIC_RELEASE);
        else head = list;
        tail = list;
    }
    return true;
}

void UsbDescriptorQueue::takeFrom(UsbDescriptorQueue& source)
{
    if (source.empty()) return;
    retained = source.retained; // Every list merged here belongs to the same board and direction.
    if (tail) __atomic_store_n(&tail->nextInQueue, source.head, __ATOMIC_RELEASE);
    else head = source.head;
    tail = source.tail;
    source.head = source.tail = nullptr;
}

void UsbDescriptorQueue::retire(bool delivered)
{
    auto *item = head;
    head = item->queuedNext();
    if (!head) tail = nullptr;
    item->finish(delivered);
    if (retained) __atomic_fetch_sub(retained, 1u, __ATOMIC_RELAXED);
}

int UsbReplies::post(unsigned index, CDMADescriptor *list)
{
    if (stopped || !cores || cores > 8 || index >= cores) return -8;
    UsbDescriptorQueue retained;
    if (!retained.append(list)) {
        retained.cancel();
        return -8;
    }
    return postRetained(index, retained);
}

int UsbReplies::postRetained(unsigned index, UsbDescriptorQueue& retained)
{
    if (stopped || index >= cores || cores > 8) {
        retained.cancel();
        return -8;
    }
    for (auto *d = retained.head; d; d = d->queuedNext()) {
        if (!d->callbackLock || (d->wordCount() && (!(d->command >> 31) || !d->payload))) {
            retained.cancel();
            return -8;
        }
    }
    core[index].queue.takeFrom(retained);
    return 0;
}

bool UsbReplies::pending() const
{
    for (const auto& c : core) if (!c.queue.empty()) return true;
    return false;
}

bool UsbReplies::expectsData() const
{
    for (const auto& c : core)
        for (auto *d = c.queue.head; d; d = d->queuedNext())
            if (d->wordCount()) return true;
    return false;
}

void UsbReplies::cancel()
{
    stopped = true;
    for (auto& c : core) {
        while (!c.queue.empty()) c.queue.retire(false);
        c.offset = 0;
        c.recordRemaining = 0;
    }
    frameRemaining = 0;
}

int UsbReplies::fail()
{
    cancel();
    return -6;
}

int UsbReplies::accept(const uint32_t *words, size_t count)
{
    if (stopped || !cores || cores > 8 || (!words && count)) return -8;
    while (count) {
        if (stopped) return -6;
        if (!frameRemaining) {
            uint32_t header = *words++;
            --count;
            unsigned index = (header >> 12) & 15;
            uint8_t sequence = static_cast<uint8_t>(header >> 16);
            if ((header >> 24) != 0xdd || index >= cores ||
                (synchronized && sequence != nextSequence)) return fail();
            synchronized = true;
            nextSequence = static_cast<uint8_t>(sequence + 1);
            route = index;
            frameRemaining = header & 0xfff;
            continue;
        }
        Core& c = core[route];
        auto& queue = c.queue;
        while (!queue.empty() && !queue.head->wordCount()) queue.retire(true);
        if (stopped || queue.empty()) return fail();
        auto *dst = queue.head;
        unsigned take = dst->wordCount() - c.offset;
        if (take > frameRemaining) take = frameRemaining;
        if (take > count) take = static_cast<unsigned>(count);
        // Validate the DSP record stream before copying this span or calling
        // completion. Each route can carry a continuation across USB frames.
        for (unsigned i = 0; i < take;) {
            if (!c.recordRemaining) {
                uint32_t header = words[i];
                if ((header >> 24) != 0x80 || !(header & 0xffff)) return fail();
                c.recordRemaining = header & 0xffff;
            }
            unsigned chunk = take - i;
            if (chunk > c.recordRemaining) chunk = c.recordRemaining;
            c.recordRemaining -= chunk;
            i += chunk;
        }
        __builtin_memcpy(static_cast<uint32_t *>(dst->payload) + c.offset, words, take * 4u);
        c.offset += take;
        frameRemaining -= take;
        words += take;
        count -= take;
        if (c.offset == dst->wordCount()) {
            c.offset = 0;
            queue.retire(true);
            // Fences following this completed destination share its ordering
            // point. A trailing fence will never cause another IN request.
            while (!stopped && !queue.empty() && !queue.head->wordCount())
                queue.retire(true);
        }
    }
    return 0;
}

// Transfer ownership is committed one completed USB request at a time. A
// descriptor spanning requests stays retained until its final word is sent.
int UsbDescriptorQueue::sendFrame(unsigned index, uint8_t& sequence, unsigned& offset,
                                  SendUsbFrame send, void *context)
{
    if (empty() || !send || index >= 8) return -8;
    UsbCommandBuilder frame(index, sequence);
    unsigned complete = 0, nextOffset = offset;
    for (auto *d = head; d && frame.frame().count < 255; d = d->queuedNext()) {
        unsigned copied = frame.append(*d, nextOffset);
        if (!copied || !d->callbackLock) return -8;
        nextOffset += copied;
        if (nextOffset < d->wordCount()) break;
        ++complete;
        nextOffset = 0;
    }
    int result = send(context, frame.frame(), frame.bytes());
    if (result) return result;
    ++sequence;
    offset = nextOffset;
    while (complete--) retire(true);
    return 0;
}

bool UsbDescriptorQueue::matchesUsbStartup(unsigned core) const
{
    uint32_t words[2];
    if (!head || head->wordCount() != 2 || !head->readable() || !head->callbackLock) return false;
    head->Read(words, 0, 2);
    if (words[0] != 0x00230002 || words[1] != 1) return false;
    auto *next = head->queuedNext();
    if (core) return next == nullptr;
    if (!next || next->wordCount() != 2 || !next->readable() || !next->callbackLock ||
        next->queuedNext()) return false;
    next->Read(words, 0, 2);
    return words[0] == 0x00100002; // second word is UA's current device date
}

int sendUsbStartup(UsbDescriptorQueue (&queues)[8], unsigned cores, uint8_t& sequence,
                    SendUsbFrame send, void *context)
{
    // Validate the whole stock-generated submission before the first USB write.
    if (cores != 2 && cores != 8) return -8;
    for (unsigned i = 0; i < 8; ++i)
        if (i < cores ? !queues[i].matchesUsbStartup(i) : !queues[i].empty()) return -8;
    for (unsigned step = 1; step <= cores; ++step) {
        unsigned core = step % cores, offset = 0;
        int result = queues[core].sendFrame(core, sequence, offset, send, context);
        if (result) return result;
    }
    return 0;
}
