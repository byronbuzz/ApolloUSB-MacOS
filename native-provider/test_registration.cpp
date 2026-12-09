#include "stock_board.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

// Stock API test doubles. The production provider binds all of these symbols
// to build 464 in the kernel collection. No licence state is synthesized here.
int CUAD2Object::AddRef() { return ++references; }
int CUAD2Object::RemoveRef() {
    int n = --references;
    assert(n >= 0);
    if (!n) delete this;
    return n;
}
CUAD2Device::~CUAD2Device() = default;
int CUAD2Device::AddRef() { return CUAD2Object::AddRef(); }
int CUAD2Device::RemoveRef() { return CUAD2Object::RemoveRef(); }
int CUAD2Device::Initialize() { return 0; }
int CUAD2Device::QueryInterface(UAD2DeviceInterface, void **) { return -10; }
unsigned CUAD2Device::NumDSPs() { return cores; }
unsigned CUAD2Device::NumPlugins() { return 0; }
int CUAD2Device::GetPluginAuth(UAD2PluginAuth *, unsigned, unsigned) { return -10; }
int CUAD2Device::StartPluginDemo(unsigned) { return -10; }
int CUAD2Device::LoadAuthorizationBlock(CUAOS::DMABuffer *, unsigned, unsigned) { return -10; }
int CUAD2Device::LoadTimeDemoBlock(CUAOS::DMABuffer *, unsigned, unsigned) { return -10; }
int CUAD2Device::LoadFirmware(CUAOS::DMABuffer *, unsigned, unsigned) { return -10; }
void CUAD2Device::SetAllocationEnabled(int on) { allocation = on; }
int CUAD2Device::AllocationEnabled() { return allocation; }
void CUAD2Device::SetAllocationErrorDisabled() { allocation = 0; }
void CUAD2Device::ChangeLogger(CUALogger *) {}
void CUAD2Device::DeleteOldLoggerData() {}
void CUAD2Device::SetConnected(int on) { connected = on; }
int CUAD2Device::GetAuthReceipt(unsigned char *) { return -10; }
int CUAD2Device::GetAuthSequenceNumber(unsigned *) { return -10; }
int CUAD2Device::updatePluginAuthInfo(bool) { return 0; }
unsigned CDeviceBus::BusTypeForDevice(IUAD2Device *b) { return (b->Type() == 16 || b->Type() == 17) ? 3 : 0; }

static unsigned destroyed;
class Core final : public UsbResourceDSP {
public:
    using UsbResourceDSP::UsbResourceDSP;
    ~Core() override { ++destroyed; }
    void QueueDescriptors(CDMADescriptor *, CDMADescriptor *) override { assert(false); }
    void ServiceQueues() override {}
    unsigned NumPendingMessages() override { return 0; }
    unsigned ReadMessages(DSPMessage *, unsigned) override { return 0; }
    void ResetDSP() override {}
};
class Board final : public UsbOctoDevice {
public:
    int StartTransport(unsigned, unsigned) override { return 0; }
    void StopTransport(UAD2StopTransportReason) override {}
    void DumpStateToLog() override {}
    int DumpWatchdogTimersToLog() override { return -10; }
    unsigned held() const { return references; }
};
struct TestSlot {
    IUAD2Device *entry = nullptr;
    IUAD2DSP *chips[8]{};
};
static TestSlot slots[2];
static TestSlot& slotFor(IUAD2Device *board) { return slots[board->Type() == 16 ? 0 : 1]; }
static unsigned addCalls, removeCalls, queries, missing, corrupt;
static bool skipBoard, retainOnRemove;
int CDeviceManager::AddDevice(IUAD2Device *board) {
    ++addCalls;
    if (skipBoard) return 0;
    auto& slot = slotFor(board);
    assert(!slot.entry);
    slot.entry = board;
    board->AddRef();
    for (unsigned i = 0; i < board->NumDSPs(); ++i) if (i != missing) {
        slot.chips[i] = board->DSP(i);
        slot.chips[i]->AddRef();
    }
    return 0;
}
int CDeviceManager::RemoveDevice(IUAD2Device *board) {
    auto& slot = slotFor(board);
    assert(slot.entry == board);
    ++removeCalls;
    if (retainOnRemove) return -23;
    for (auto& core : slot.chips) if (core) { core->RemoveRef(); core = nullptr; }
    slot.entry = nullptr;
    board->RemoveRef();
    return 0;
}
IUAD2Device *CDeviceManager::LockDeviceHwID(unsigned long long id) {
    for (auto& slot : slots) if (slot.entry && slot.entry->Hwid() == id) {
        slot.entry->AddRef();
        return slot.entry;
    }
    return nullptr;
}
void CDeviceManager::UnlockDevice(IUAD2Device *board) { board->RemoveRef(); }
int CAllocator::GetDSPInfo(IUAD2DSP *core, UAD2DSPInfo *out, unsigned rate) {
    ++queries;
    unsigned i = core->Index();
    if (slotFor(core->Device()).chips[i] != core) return -20;
    assert(!rate);
    UAPoolProperty p;
    assert(!core->GetProperty(static_cast<DSPProperty>(6), &p, sizeof(p)));
    auto *words = out->words;
    words[0] = 80;
    words[2] = 1;
    const unsigned offsets[] = {5, 7, 10, 13};
    for (unsigned j = 0; j < 4; ++j) {
        const unsigned reserve = j ? (p.scratch[j-1] + 1u) & ~1u : 0;
        words[offsets[j]] = (p.sizes[j] & ~1u) - reserve;
        if (j) words[offsets[j]+2] = reserve;
    }
    if (i == corrupt) ++words[10];
    return 0;
}
static Board *createBoard(unsigned count, UAUsbDevice& unit, CDeviceManager& manager)
{
    unit.hardware_id = 31 + count;
    unit.dsp_count = count;
    unit.device_type = count == 8 ? 17 : 16;
    unit.firmware = 9;
    for (unsigned i = 0; i < count; ++i) {
        auto& chip = unit.dsps[i];
        chip.index = i;
        chip.architecture = 1;
        for (unsigned j = 0; j < 4; ++j) chip.pools.sizes[j] = 100+i+j;
    }
    auto *board = new Board;
    assert(!board->initializeBoard(unit, &manager));
    for (unsigned i = 0; i < count; ++i) assert(!board->adoptDSP(new Core(*board, unit.dsps[i])));
    board->SetConnected(1);
    return board;
}

int main() {
    CDeviceManager manager;
    CAllocator allocator;
    for (unsigned count : {2u, 8u})
    for (int scenario = 0; scenario < 5; ++scenario) {
        UAUsbDevice unit{};
        auto *board = createBoard(count, unit, manager);
        auto& entry = slotFor(board).entry;
        UsbRegistration reg;
        addCalls = removeCalls = queries = 0;
        missing = scenario == 1 ? count-1 : 100;
        corrupt = scenario == 2 ? 1 : 100;
        skipBoard = scenario == 3;
        retainOnRemove = scenario == 4;
        int rc = reg.attach(manager, allocator, *board, unit);
        assert(addCalls == 1);
        if (scenario == 0 || scenario == 4) {
            assert(!rc && queries == count && reg.attached());
            UsbRegistration duplicate;
            assert(duplicate.attach(manager, allocator, *board, unit) == -23 && addCalls == 1);
            if (retainOnRemove) {
                assert(reg.detach() && reg.attached() && entry == board);
                retainOnRemove = false;
            }
            assert(!reg.detach());
        } else {
            assert(rc && !reg.attached() && !entry);
            assert(removeCalls == (skipBoard ? 0u : 1u));
        }
        assert(!reg.detach() && !entry && board->held() == 1);
        board->RemoveRef();
    }
    // Removing or reattaching one board must preserve the other board's DSP ownership.
    UAUsbDevice satellite{}, twin{};
    auto *octoBoard = createBoard(8, satellite, manager);
    auto *twinBoard = createBoard(2, twin, manager);
    UsbRegistration octoReg, twinReg;
    assert(!octoReg.attach(manager, allocator, *octoBoard, satellite));
    assert(!twinReg.attach(manager, allocator, *twinBoard, twin));
    assert(!octoReg.detach() && twinReg.attached());
    UAD2DSPInfo info{};
    assert(!allocator.GetDSPInfo(twinBoard->DSP(1), &info, 0));
    assert(!octoReg.attach(manager, allocator, *octoBoard, satellite));
    assert(!twinReg.detach());
    assert(!allocator.GetDSPInfo(octoBoard->DSP(7), &info, 0));
    assert(!octoReg.detach());
    octoBoard->RemoveRef();
    twinBoard->RemoveRef();
    assert(destroyed == 60);
    puts("Verified two- and eight-core attach, duplicate rejection, partial allocator rollback and retained removal");
}
