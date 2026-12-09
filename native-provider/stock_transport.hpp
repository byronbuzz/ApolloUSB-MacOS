#pragma once
#include <stddef.h>
#include <stdint.h>

/* Only used with retained descriptors allocated by UAD2System 12.0 build 464.
   Read() is UA's routine for copying the logical words of either descriptor class. */
class CMacSpinLock;
class CDMADescriptor {
public:
    int AddRef();
    int RemoveRef();
    void Read(unsigned *destination, unsigned wordOffset, unsigned wordCount);
    unsigned wordCount() const { return command & 0xffffu; }
    CDMADescriptor *next() const { return nextInList; }
    bool readable() const {
        return wordCount() && ((command & 0x80000000u) ? payload != nullptr : wordCount() <= 4);
    }
private:
    friend struct StockDescriptorLayout;
    friend struct TestDescriptor;
    friend class UsbDescriptorQueue;
    friend class UsbReplies;
    void finish(bool delivered);
    CDMADescriptor *queuedNext() const {
        auto *next = __atomic_load_n(&nextInQueue, __ATOMIC_ACQUIRE);
        return next == this ? nullptr : next;
    }
    [[maybe_unused]] uintptr_t dispatch;
    uint32_t command;
    [[maybe_unused]] uint32_t inlineTail[3];
    [[maybe_unused]] uint8_t privateState[0x28 - 0x18];
    void (*callback)(void *, unsigned);
    void *callbackContext;
    unsigned callbackArgument;
    [[maybe_unused]] unsigned reserved;
    [[maybe_unused]] void *dmaBuffer;
    void *payload;
    [[maybe_unused]] uint64_t address;
    CDMADescriptor *nextInList;
    CDMADescriptor *nextInQueue;
    [[maybe_unused]] uintptr_t padding;
    CMacSpinLock *callbackLock;
};
struct StockDescriptorLayout {
    static_assert(offsetof(CDMADescriptor, callback) == 0x28);
    static_assert(offsetof(CDMADescriptor, callbackArgument) == 0x38);
    static_assert(offsetof(CDMADescriptor, nextInQueue) == 0x60);
    static_assert(offsetof(CDMADescriptor, callbackLock) == 0x70);
    static_assert(offsetof(CDMADescriptor, nextInList) == 0x58, "submitted descriptor list");
    static_assert(offsetof(CDMADescriptor, command) == 8, "descriptor control word");
    static_assert(offsetof(CDMADescriptor, payload) == 0x48, "logical data");
};

struct UsbCommandFrame {
    uint8_t count, dsp, sequence, magic;
    uint32_t data[255];
};
static_assert(sizeof(UsbCommandFrame) == 1024, "one USB bulk frame");

/* The board owns its sequence counter. The worker commits it after a successful OUT.
   A descriptor can span frames and one frame can contain several descriptors. */
class UsbCommandBuilder {
public:
    UsbCommandBuilder(unsigned index, uint8_t sequence);
    unsigned append(CDMADescriptor& descriptor, unsigned offset);
    const UsbCommandFrame& frame() const { return current; }
    size_t bytes() const { return sizeof(uint32_t) * (1u + current.count); }
private:
    UsbCommandFrame current;
    bool validDsp;
};

// The submitting worker retains the stock list throughout this synchronous call.
using SendUsbFrame = int (*)(void *, const UsbCommandFrame&, size_t);
int sendDescriptorList(unsigned index, CDMADescriptor *first, uint8_t& sequence,
                       SendUsbFrame send, void *context);

// Each board serializes queue mutation, receive parsing and cancellation.
// Completion callbacks run after unlinking the descriptor. The original
// submission link belongs to UA and is never used to splice posted batches.
class UsbDescriptorQueue {
public:
    UsbDescriptorQueue() = default;
    UsbDescriptorQueue(const UsbDescriptorQueue&) = delete;
    UsbDescriptorQueue& operator=(const UsbDescriptorQueue&) = delete;
    bool append(CDMADescriptor *list);
    // Optional per-board diagnostic count, shared across moves of a retained list.
    void countRetained(unsigned& count) { retained = &count; }
    void takeFrom(UsbDescriptorQueue& source);
    void cancel() { while (!empty()) retire(false); }
    int sendFrame(unsigned dsp, uint8_t& sequence, unsigned& offset,
                  SendUsbFrame send, void *context);
    bool empty() const { return head == nullptr; }
    bool matchesUsbStartup(unsigned core) const;
    void retire(bool delivered);
private:
    friend class UsbReplies;
    CDMADescriptor *head = nullptr;
    CDMADescriptor *tail = nullptr;
    unsigned *retained = nullptr;
};

int sendUsbStartup(UsbDescriptorQueue (&queues)[8], unsigned cores, uint8_t& sequence,
                    SendUsbFrame send, void *context);

class UsbReplies {
public:
    explicit UsbReplies(unsigned count) : cores(count) {}
    unsigned count() const { return cores; }
    bool configure(unsigned n) {
        if (cores || (n != 2 && n != 8)) return false;
        cores = n;
        return true;
    }
    ~UsbReplies() { cancel(); }
    int post(unsigned dsp, CDMADescriptor *list);
    int postRetained(unsigned dsp, UsbDescriptorQueue& list);
    bool pending() const;
    bool expectsData() const;
    int accept(const uint32_t *words, size_t wordCount);
    void cancel();
private:
    struct Core {
        UsbDescriptorQueue queue;
        unsigned offset = 0;
        unsigned recordRemaining = 0;
    } core[8];
    unsigned cores;
    unsigned route = 0, frameRemaining = 0;
    uint8_t nextSequence = 0;
    bool synchronized = false, stopped = false;
    int fail();
};
