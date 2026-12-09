#include "octo_board.hpp"
#include "twin_mixer.hpp"

class OctoDSP final : public UsbResourceDSP {
public:
    OctoDSP(NativeOcto& board, const UAUsbDSP& info, OctoTransport& io)
        : UsbResourceDSP(board, info), transport(io) {}
    // The creation reference belongs to the board. An external borrower that
    // retains a core also keeps its parent and closed transport object alive.
    int AddRef() override {
        owner.AddRef();
        return CUAD2Object::AddRef();
    }
    int RemoveRef() override {
        IUAD2Device *board = &owner;
        int remaining = CUAD2Object::RemoveRef();
        if (remaining > 0) board->RemoveRef();
        return remaining;
    }
    void QueueDescriptors(CDMADescriptor *tx, CDMADescriptor *rx) override {
        transport.queue(Index(), tx, rx);
    }
    int GetProperty(DSPProperty prop, void *dest, unsigned size) override {
        unsigned p = static_cast<unsigned>(prop);
        if (p == 0 || p == 2 || p == 3) transport.requestMeter(Index());
        return UsbResourceDSP::GetProperty(prop, dest, size);
    }
    void ServiceQueues() override {} // UAD2Usb.sys 0x140001470; QueueDescriptors schedules I/O.
    void ResetDSP() override {}      // Same Windows USB slot. No firmware or board reset.
    // OCTO bulk replies complete posted DMA descriptors. Its 32-byte
    // interrupt record goes to a separate device extension (0x140001df0).
    // No producer for the Windows USB DSP-message ring has been identified.
    unsigned NumPendingMessages() override { return 0; }
    unsigned ReadMessages(DSPMessage *, unsigned) override { return 0; }
private:
    OctoTransport& transport;
};

int NativeOcto::attach(IOService& client, IOUSBHostInterface& iface,
                       CDeviceManager& manager, CAllocator& allocator)
{
    UAUsbDevice hardware{};
    int result = transport.open(client, iface, hardware);
    if (result) return result;
    client.retain();
    serviceOwner = &client;
    iface.retain();
    dmaOwner = &iface;
    result = initializeBoard(hardware, dmaOwner);
    for (unsigned i = 0; !result && i < hardware.dsp_count; ++i) {
        auto *core = new OctoDSP(*this, hardware.dsps[i], transport);
        if (!core) { result = -1; break; }
        result = adoptDSP(core);
        if (result) core->RemoveRef();
    }
    if (!result) {
        client.setProperty("UADUSBAttachStage", "DSP connect");
        SetConnected(1);
        _connectToDsps(1, 1);
        result = transport.finishStartup();
    }
    if (!result) {
        // The stock method only sets validAuth after verifying the physical
        // 0x80030302 reply and the nonce from this request (ARM64e 0x221a8).
        client.setProperty("UADUSBAttachStage", "Hardware authorisation");
        result = updatePluginAuthInfo(true);
        if (!result && !validAuth) result = -92;
    }
    if (!result) {
        if (hardware.device_type == 16) {
            auto *candidate = new UsbTwinAudio(*this);
            int audioResult = candidate ? candidate->initialize(client,iface) : -1;
            if (!audioResult) audio = candidate;
            else delete candidate;
            // Selector 136 uses the board's mailbox independently of the
            // audio rings. Preserve either interface when its sibling fails.
            auto *deviceMixer = new UsbTwinMixer;
            int mixerResult = deviceMixer ? deviceMixer->initialize(*this,iface) : -1;
            if (!mixerResult) mixer = deviceMixer;
            else delete deviceMixer;
            client.setProperty("UADUSBMixerInitStatus",static_cast<uint32_t>(mixerResult),32);
            client.setProperty("UADUSBAudioInitStatus",static_cast<uint32_t>(audioResult),32);
        }
        client.setProperty("UADUSBAttachStage", "Device manager");
        result = registration.attach(manager, allocator, *this, hardware);
    }
    if (!result) SetAllocationEnabled(1);
    else {
        disconnect();
        transport.publishResult(client);
    }
    return result;
}

int NativeOcto::QueryInterface(UAD2DeviceInterface which, void **out)
{
    if (!out) return -28;
    if (which == 0 && mixer) {
        mixer->AddRef();
        *out = static_cast<IUAD2DeviceMixer *>(mixer);
        return 0;
    }
    if (which == 1 && audio) {
        audio->AddRef();
        *out = static_cast<IUAD2AudioExtension *>(audio);
        return 0;
    }
    return UsbOctoDevice::QueryInterface(which,out);
}

int NativeOcto::ClockSourceIsAvailable(UAD2ClockSourceInfo *clock)
{
    if (!audio) return UsbOctoDevice::ClockSourceIsAvailable(clock);
    if (!mixer || !clock) return 0;
    for (unsigned i=0; i<audio->catalog.clockCount; ++i) {
        if (audio->catalog.clocks[i].code != clock->code) continue;
        // CPcieDeviceMixer::ClockSourceIsAvailable, Twin mixer type 2.
        bool adat = (mixer->GetOtherParam(0x21) & 0x10) != 0;
        return clock->code == 12 || (adat ? clock->code == 5 : clock->code == 0);
    }
    return 0;
}

int NativeOcto::DeviceRequest(unsigned command, unsigned char *input, unsigned inputSize,
                              unsigned char *out, unsigned capacity, unsigned *returned)
{
    if (command != 0x12 || Type() != 16)
        return UsbOctoDevice::DeviceRequest(command, input, inputSize, out, capacity, returned);
    if (!returned) return -8;
    *returned = 0;
    uint32_t versions[3];
    if (inputSize || !out || capacity < sizeof(versions)) return -22;
    if (!Connected() || !transport.copyVersions(versions)) return -92;
    __builtin_memcpy(out, versions, sizeof(versions));
    *returned = sizeof(versions);
    return 0;
}

int NativeOcto::StartTransport(unsigned, unsigned flags)
{
    int result = transport.begin();
    if (!result && (flags & 1)) _connectToDsps(1, 1);
    return result;
}

void NativeOcto::StopTransport(UAD2StopTransportReason reason) { transport.pause(reason); }

void NativeOcto::DumpStateToLog()
{
    IOLog("UAD USB model %u: %u cores, connected %d, allocation %d\n",
          Type(), NumDSPs(), Connected(), AllocationEnabled());
}

int NativeOcto::disconnect()
{
    SetAllocationErrorDisabled();
    SetConnected(0);
    if (audio) audio->disconnect();
    if (mixer) mixer->disconnect();
    transport.close();
    return registration.detach();
}

NativeOcto::~NativeOcto()
{
    delete mixer;
    delete audio;
    if (dmaOwner) dmaOwner->release();
    if (serviceOwner) serviceOwner->release();
}
