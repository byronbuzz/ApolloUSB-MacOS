#include "stock_provider.hpp"

void UsbResourceDSP::updateMeter(uint32_t status, uint32_t word)
{
    __atomic_store_n(&liveStatus, status & 0x7fu, __ATOMIC_RELAXED);
    __atomic_store_n(&liveMeter, word, __ATOMIC_RELAXED);
}

unsigned UsbResourceDSP::Index() { return chip.index; }
IUAD2Device *UsbResourceDSP::Device() { return &owner; }

int UsbResourceDSP::GetProperty(DSPProperty p, void *data, unsigned capacity)
{
    const unsigned property = static_cast<unsigned>(p);
    if (property == 0 || property == 2 || property == 3) {
        if (!data || capacity < 4) return -8;
        uint32_t value = property == 0 ? __atomic_load_n(&liveMeter, __ATOMIC_RELAXED)
                                       : __atomic_load_n(&liveStatus, __ATOMIC_RELAXED);
        if (property == 2) value = value ? 2u : 0u;
        __builtin_memcpy(data, &value, sizeof(value));
        return 0;
    }
    return ua_usb_dsp_property(&chip, property, data, capacity);
}

unsigned UsbResourceDSP::PropertySize(DSPProperty p)
{
    // Stock table at 0x5960. Some internally queried scalars have no public size.
    constexpr unsigned sizes[] = {4, 0, 4, 4, 0, 0, 44, 0, 0, 4, 4};
    unsigned index = static_cast<unsigned>(p);
    return index < sizeof(sizes) / sizeof(sizes[0]) ? sizes[index] : 0;
}

int UsbResourceDSP::QueryInterface(UAD2DSPInterface, void **out)
{
    if (out) *out = nullptr;
    return -10; // CPcieDSP::QueryInterface in this build
}

int UsbRegistration::attach(CDeviceManager& target, CAllocator& allocator, IUAD2Device& board,
                            const UAUsbDevice& usb)
{
    if (manager || !usb.hardware_id || !usb.dsp_count ||
        usb.dsp_count > UA_MAX_DSPS || board.NumDSPs() != usb.dsp_count ||
        board.Hwid() != usb.hardware_id || board.Type() != usb.device_type ||
        CDeviceBus::BusTypeForDevice(&board) != 3)
        return -8;
    UAD2DeviceInfo info{};
    if (board.GetDeviceInfo(&info, sizeof(info)) || info.words[0] != sizeof(info) ||
        info.words[1] != usb.device_type || info.words[2] != usb.dsps[0].architecture ||
        info.words[3] != usb.dsp_count || info.words[9] != usb.firmware)
        return -8;
    for (unsigned i = 0; i < usb.dsp_count; ++i) {
        IUAD2DSP *chip = board.DSP(i);
        if (!chip || chip->Device() != &board || chip->Index() != i) return -8;
        uint32_t actualWord;
        const unsigned scalarProperties[] = {1, 7, 8};
        for (unsigned p : scalarProperties) {
            uint32_t expected;
            if (ua_usb_dsp_property(&usb.dsps[i], p, &expected, sizeof(expected)) ||
                chip->GetProperty(static_cast<DSPProperty>(p), &actualWord, sizeof(actualWord)) ||
                expected != actualWord) return -8;
        }
        UAPoolProperty actual{};
        if (chip->GetProperty(static_cast<DSPProperty>(6), &actual, sizeof(actual)) ||
            __builtin_memcmp(&actual, &usb.dsps[i].pools, sizeof(actual)))
            return -8;
    }
    IUAD2Device *existing = target.LockDeviceHwID(usb.hardware_id);
    if (existing) {
        target.UnlockDevice(existing);
        return -23;
    }
    target.AddRef();
    int result = target.AddDevice(&board);
    IUAD2Device *registered = target.LockDeviceHwID(usb.hardware_id);
    const bool present = registered == &board;
    if (registered) target.UnlockDevice(registered);
    if (!present) {
        target.RemoveRef();
        return result ? result : -23;
    }

    board.AddRef();
    manager = &target;
    device = &board;
    // AddDevice loops over all cores but does not propagate AddDSP failures.
    // Ask the allocator about each actual object before accepting the board.
    for (unsigned i = 0; !result && i < usb.dsp_count; ++i) {
        UAD2DSPInfo info{};
        result = allocator.GetDSPInfo(board.DSP(i), &info, 0);
        if (!result && ua_usb_verify_pool_info(&usb.dsps[i], info.words)) result = -8;
        const unsigned scratchOffsets[] = {9, 12, 15};
        for (unsigned pool = 0; !result && pool < 3; ++pool) {
            uint32_t scratch = usb.dsps[i].pools.scratch[pool];
            if (info.words[scratchOffsets[pool]] != ((scratch + 1u) & ~1u)) result = -8;
        }
    }
    if (result) {
        int removal = detach();
        if (removal) return removal;
    }
    return result;
}

int UsbRegistration::detach()
{
    if (!manager) return 0;
    int result = manager->RemoveDevice(device);
    IUAD2Device *remaining = manager->LockDeviceHwID(device->Hwid());
    bool present = remaining == device;
    if (remaining) manager->UnlockDevice(remaining);
    if (present) return result ? result : -23;
    CDeviceManager *retainedManager = manager;
    IUAD2Device *retainedBoard = device;
    manager = nullptr;
    device = nullptr;
    retainedBoard->RemoveRef();
    retainedManager->RemoveRef();
    return result;
}
