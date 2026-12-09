#include "octo_board.hpp"
#include <IOKit/IOKitKeys.h>
#include <IOKit/IONotifier.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSString.h>

// External metaclass identity and offsets from the hash-pinned system kext.
// The opt-in marker exists only in the prepared research personality.
class com_uaudio_driver_UAD2System {
public:
    class MetaClass : public OSMetaClass { public: OSObject *alloc() const override; };
    static MetaClass gMetaClass;
};
static constexpr char buildPin[] = "4C2F2CCF-453F-3CA2-B9A7-37826E42D202";

class UADResearchOcto : public IOService {
    OSDeclareDefaultStructors(UADResearchOcto)
public:
    bool start(IOService *provider) override {
        if (!OSDynamicCast(IOUSBHostInterface, provider) || !IOService::start(provider)) return false;
        gate = IOLockAlloc();
        if (!gate) { IOService::stop(provider); return false; }
        registerService();
        return true;
    }

    bool activate(CDeviceManager& manager, CAllocator& allocator) {
        IOLockLock(gate);
        auto *interface = OSDynamicCast(IOUSBHostInterface, getProvider());
        if (!stopped && !isInactive() && interface && !board) {
            board = new NativeOcto;
            if (board) {
                int result = board->attach(*this, *interface, manager, allocator);
                setProperty("UADUSBRegistrationStatus", static_cast<uint32_t>(result), 32);
                if (result && !board->registered()) { board->RemoveRef(); board = nullptr; }
            }
        }
        bool retained = board != nullptr;
        IOLockUnlock(gate);
        return retained;
    }

    bool deactivate(bool ending) {
        if (!gate) return true;
        IOLockLock(gate);
        stopped |= ending;
        if (board) {
            int result = board->disconnect();
            if (result) IOLog("UAD USB: RemoveDevice returned %d\n", result);
            if (!board->registered()) { board->RemoveRef(); board = nullptr; }
        }
        const bool removed = board == nullptr;
        IOLockUnlock(gate);
        return removed;
    }

    bool hasBoard() {
        IOLockLock(gate);
        bool active = board != nullptr;
        IOLockUnlock(gate);
        return active;
    }
    bool didTerminate(IOService *provider, IOOptionBits options, bool *defer) override {
        deactivate(true);
        return IOService::didTerminate(provider, options, defer);
    }
    void stop(IOService *provider) override {
        deactivate(true);
        IOService::stop(provider);
    }
    void free() override {
        if (gate) IOLockFree(gate);
        IOService::free();
    }
private:
    IOLock *gate = nullptr;
    NativeOcto *board = nullptr;
    bool stopped = false;
};
OSDefineMetaClassAndStructors(UADResearchOcto, IOService)

class UADResearchManager : public IOService {
    OSDeclareDefaultStructors(UADResearchManager)
public:
    bool start(IOService *system) override {
        if (!system || system->getMetaClass() != &com_uaudio_driver_UAD2System::gMetaClass)
            return false;
        auto *pin = OSDynamicCast(OSString, system->getProperty("UADUSBResearchBuild"));
        if (!pin || !pin->isEqualTo(buildPin) || !IOService::start(system)) return false;
        gate = IOLockAlloc();
        // System::start constructs these two objects before publishing its service.
        const auto *base = reinterpret_cast<const unsigned char *>(system);
        __builtin_memcpy(&manager, base + 0xf0, sizeof(manager));
        __builtin_memcpy(&allocator, base + 0xe0, sizeof(allocator));
        if (!gate || !manager || !allocator) { IOService::stop(system); return false; }
        manager->AddRef();
        allocator->AddRef();
        retained = true;
        OSDictionary *match = serviceMatching("UADResearchOcto");
        if (match) {
            notification = addMatchingNotification(gIOMatchedNotification, match, matched, this);
            match->release();
        }
        if (!notification) { shutdown(); IOService::stop(system); return false; }
        return true;
    }
    void stop(IOService *system) override {
        shutdown();
        IOService::stop(system);
    }
    void free() override {
        if (gate) IOLockFree(gate);
        IOService::free();
    }
private:
    static bool matched(void *target, void *, IOService *service, IONotifier *) {
        auto& self = *static_cast<UADResearchManager *>(target);
        auto *usb = OSDynamicCast(UADResearchOcto, service);
        if (!usb) return true;
        IOLockLock(self.gate);
        // Each physical interface owns its transport and descriptor epoch.
        UADResearchOcto **available = nullptr;
        bool alreadyOwned = false;
        for (auto& slot : self.current) {
            if (slot && !slot->hasBoard()) { slot->release(); slot = nullptr; }
            if (slot == usb) alreadyOwned = true;
            if (!slot && !available) available = &slot;
        }
        if (available && !alreadyOwned && !self.isInactive() &&
            usb->activate(*self.manager, *self.allocator)) {
            usb->retain();
            *available = usb;
        }
        IOLockUnlock(self.gate);
        return true;
    }
    void shutdown() {
        if (notification) { notification->remove(); notification = nullptr; }
        for (auto& slot : current) {
            if (slot) { slot->deactivate(false); slot->release(); slot = nullptr; }
        }
        if (retained) { allocator->RemoveRef(); manager->RemoveRef(); retained = false; }
        manager = nullptr;
        allocator = nullptr;
    }
    IOLock *gate = nullptr;
    CDeviceManager *manager = nullptr;
    CAllocator *allocator = nullptr;
    UADResearchOcto *current[2]{};
    IONotifier *notification = nullptr;
    bool retained = false;
};
OSDefineMetaClassAndStructors(UADResearchManager, IOService)
