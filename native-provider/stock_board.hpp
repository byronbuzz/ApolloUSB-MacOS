#pragma once
#include "stock_provider.hpp"
#include <stddef.h>

// UA's shared device implementation. Layout is pinned to the constructor prefix
// in CPcieDevice at 0xbfe0, the CUAD2Device destructor, and its scalar accessors.
class CUAD2Device : public IUAD2Device {
public:
    int Initialize();
    int AddRef() override;
    int RemoveRef() override;
    int QueryInterface(UAD2DeviceInterface, void **) override;
    unsigned NumDSPs() override;
    int LoadAuthorizationBlock(CUAOS::DMABuffer *, unsigned, unsigned) override;
    int LoadTimeDemoBlock(CUAOS::DMABuffer *, unsigned, unsigned) override;
    int LoadFirmware(CUAOS::DMABuffer *, unsigned, unsigned) override;
    unsigned NumPlugins() override;
    int GetPluginAuth(UAD2PluginAuth *, unsigned, unsigned) override;
    int StartPluginDemo(unsigned) override;
    void SetAllocationEnabled(int) override;
    int AllocationEnabled() override;
    void SetAllocationErrorDisabled() override;
    unsigned Type() override { return model; }
    void ChangeLogger(CUALogger *) override;
    int ClockSourceIsAvailable(UAD2ClockSourceInfo *) override { return 1; }
    int Connected() override { return static_cast<int>(connected); }
    void *DMAContext() override { return dmaContext; }
    int GetAuthReceipt(unsigned char *) override;
    int GetAuthSequenceNumber(unsigned *) override;
    virtual void DeleteOldLoggerData();
    virtual void SetConnected(int);
protected:
    ~CUAD2Device() override;
    int updatePluginAuthInfo(bool);
    void _connectToDsps(int, int);
    void *mutex = nullptr;
    CUALogger *logger = nullptr;
    unsigned authInfoState = 0;
    unsigned authTable[768]{};
    unsigned validAuth = 0, allocation = 0, allocationError = 0;
    uint64_t authRequest = 0;
    unsigned authField = 0, connected = 0, active = 1, reserved = 0;
    unsigned model = 0, boardField = 0, cores = 0, connectFlag = 0;
    CUALogger *oldLogger = nullptr;
    void *dmaContext = nullptr;
    friend struct StockBoardLayout;
};
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winvalid-offsetof"
struct StockBoardLayout {
    static_assert(__builtin_offsetof(CUAD2Device, mutex) == 0x10);
    static_assert(__builtin_offsetof(CUAD2Device, authInfoState) == 0x20);
    static_assert(__builtin_offsetof(CUAD2Device, allocation) == 0xc28);
    static_assert(__builtin_offsetof(CUAD2Device, connected) == 0xc3c);
    static_assert(__builtin_offsetof(CUAD2Device, model) == 0xc48);
    static_assert(__builtin_offsetof(CUAD2Device, cores) == 0xc50);
    static_assert(__builtin_offsetof(CUAD2Device, dmaContext) == 0xc60);
    static_assert(sizeof(CUAD2Device) == 0xc68);
};
#pragma clang diagnostic pop

// The board takes the creation reference for each DSP. Callers hold a reference
// to the board throughout their use of the borrowed DSP returned by DSP().
class UsbOctoDevice : public CUAD2Device {
public:
    int initializeBoard(const UAUsbDevice&, void *kernelDMAContext);
    int adoptDSP(IUAD2DSP *);
    IUAD2DSP *DSP(unsigned) override;
    int GetDeviceInfo(UAD2DeviceInfo *, unsigned) override;
    unsigned long long Hwid() override { return unit.hardware_id; }
    unsigned long long BusID() override { return 0; }
    unsigned BusFlags() override { return 0; } // operational SuperSpeed OCTO
    int GetBandwidthMetrics(unsigned *, unsigned *, unsigned *, unsigned *, unsigned *) override;
    int AddPluginBandwidth(unsigned, unsigned) override { return 0; }
    int RemovePluginBandwidth(unsigned, unsigned) override { return 0; }
    int SetMaxBusSpeed(unsigned) override { return 0; }
    int ChangeTransportBandwidth(unsigned) override { return 0; }
    int GetDanteInfo(UAD2DanteInfo *, unsigned) override { return -10; }
    int DeviceRequest(unsigned, unsigned char *, unsigned, unsigned char *, unsigned, unsigned *) override;
    void SetAudioAdditionalLatency(unsigned, unsigned) override {}
protected:
    ~UsbOctoDevice() override;
    UAUsbDevice unit{};
private:
    IUAD2DSP *chips[8]{};
};
