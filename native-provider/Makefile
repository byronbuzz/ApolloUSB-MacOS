CC := xcrun clang
CXX := xcrun clang++
SDK := $(shell xcrun --show-sdk-path)
OUT := build
STOCK := originals/UAD2System.kext/Contents/MacOS/UAD2System
WARN := -Wall -Wextra -Werror
FX3_IMAGES ?= ../private/firmware
FX3_PYTHON ?= ../.venv/bin/python
KERNEL := -target arm64e-apple-macos11 -mkernel -ffreestanding -O2
KCXX := $(KERNEL) -fapple-kext -fno-exceptions -fno-rtti -std=c++17
IO := -framework IOKit -framework CoreFoundation
KOBJS := $(OUT)/twin_mixer.kernel.o $(OUT)/twin_audio.kernel.o $(OUT)/twin_audio_usb.kernel.o $(OUT)/twin_duplex.kernel.o $(OUT)/kernel_usb.kernel.o $(OUT)/usb_device.kernel.o $(OUT)/stock_provider.kernel.o $(OUT)/stock_transport.kernel.o $(OUT)/stock_receive.kernel.o $(OUT)/stock_board.kernel.o $(OUT)/octo_transport.kernel.o $(OUT)/octo_board.kernel.o $(OUT)/octo_service.kernel.o
CLIENT := usb_registry.c usb_device.c
.PHONY: all check check-stock hardware
all: check-stock $(OUT)/usb-provider.o $(OUT)/inventory $(OUT)/system-inventory
# Rebuild from the two pinned local images. Only the offsets and addresses enter the executable.
.PHONY: startup-helper
startup-helper:
	@mkdir -p "$(OUT)/startup"
	$(FX3_PYTHON) startup/plan.py "$(FX3_IMAGES)" > "$(OUT)/startup/plans.h.tmp"
	mv "$(OUT)/startup/plans.h.tmp" "$(OUT)/startup/plans.h"
	$(CC) $(WARN) -std=c11 -O2 -I"$(OUT)/startup" startup/boot.c -framework IOKit -framework CoreFoundation -o "$(OUT)/startup/apollo-usb-boot"
	"$(OUT)/startup/apollo-usb-boot" --check-images "$(FX3_IMAGES)"
	plutil -lint startup/local.research.ApolloUSBBoot.plist
$(OUT):
	mkdir -p $@
check-stock:
	@cd originals && shasum -a 256 -c SHA256SUMS >/dev/null
	@echo '6119924181ced4febd32ef93c724951e4000386e52ac54ddc3564be0339b7864  $(STOCK)' | shasum -a 256 -c -
$(OUT)/%.kernel.o: %.cpp stock_provider.hpp stock_transport.hpp usb_device.h | $(OUT)
	$(CXX) $(KCXX) $(WARN) -c $< -o $@
$(OUT)/usb_device.kernel.o: usb_device.c usb_device.h | $(OUT)
	$(CC) $(KERNEL) $(WARN) -std=c11 -c $< -o $@
$(OUT)/usb-provider.o: $(KOBJS)
	xcrun ld -r -arch arm64e -o $@ $^
$(OUT)/stock_board.kernel.o: stock_board.hpp
$(OUT)/twin_mixer.kernel.o $(OUT)/twin_audio_usb.kernel.o $(OUT)/twin_duplex.kernel.o $(OUT)/kernel_usb.kernel.o $(OUT)/octo_transport.kernel.o $(OUT)/octo_board.kernel.o $(OUT)/octo_service.kernel.o: $(OUT)/%.kernel.o: %.cpp twin_mixer.hpp twin_packets.h twin_audio_usb.hpp twin_duplex.hpp twin_audio.hpp kernel_usb.hpp octo_board.hpp octo_transport.hpp stock_board.hpp stock_provider.hpp usb_device.h stock_transport.hpp | $(OUT)
	$(CXX) $(KCXX) $(WARN) -Wno-deprecated-declarations -DKERNEL -DKERNEL_EXTENSION -isystem "$(SDK)/System/Library/Frameworks/Kernel.framework/Headers" -c $< -o $@
$(OUT)/inventory: inventory.c $(CLIENT) usb_registry.h usb_device.h | $(OUT)
	$(CC) $(WARN) -std=c11 inventory.c $(CLIENT) $(IO) -o $@
$(OUT)/system-inventory: system_inventory.c $(CLIENT) usb_registry.h usb_device.h | $(OUT)
	$(CC) $(WARN) -std=c11 system_inventory.c $(CLIENT) $(IO) -o $@
$(OUT)/test-resources: test_resources.c usb_device.c usb_device.h | $(OUT)
	$(CC) $(WARN) -std=c11 -fsanitize=address,undefined test_resources.c usb_device.c -o $@
$(OUT)/test-transport: test_transport.cpp stock_transport.cpp stock_transport.hpp | $(OUT)
	$(CXX) $(WARN) -std=c++17 -isystem $(SDK)/usr/include/c++/v1 -fsanitize=address,undefined test_transport.cpp stock_transport.cpp -o $@
$(OUT)/octo_board.s: octo_board.cpp octo_board.hpp octo_transport.hpp stock_board.hpp stock_provider.hpp | $(OUT)
	$(CXX) $(KCXX) -Wno-deprecated-declarations -DKERNEL -DKERNEL_EXTENSION -isystem "$(KHDR)" -S $< -o $@
$(OUT)/stock_receive.s: stock_receive.cpp stock_transport.hpp | $(OUT)
	$(CXX) $(KCXX) -S $< -o $@
$(OUT)/test-receive: test_receive.cpp stock_receive.cpp stock_transport.cpp stock_transport.hpp | $(OUT)
	$(CXX) $(WARN) -std=c++17 -isystem $(SDK)/usr/include/c++/v1 -fsanitize=address,undefined test_receive.cpp stock_receive.cpp stock_transport.cpp -o $@
$(OUT)/test-registration: test_registration.cpp stock_board.cpp stock_provider.cpp stock_board.hpp stock_provider.hpp usb_device.c usb_device.h | $(OUT)
	$(CC) $(WARN) -std=c11 -fsanitize=address,undefined -c usb_device.c -o $(OUT)/usb_device.test.o
	$(CXX) $(WARN) -std=c++17 -isystem $(SDK)/usr/include/c++/v1 -fsanitize=address,undefined test_registration.cpp stock_board.cpp stock_provider.cpp $(OUT)/usb_device.test.o -o $@
check: all $(OUT)/twin-stall-read $(OUT)/test-stall $(OUT)/test-native-probe $(OUT)/test-duplex-pair $(OUT)/test-registration $(OUT)/test-receive $(OUT)/test-resources $(OUT)/test-transport $(OUT)/octo_board.s $(OUT)/stock_receive.s $(OUT)/twin_audio_usb.s $(OUT)/twin_mixer.s $(OUT)/twin_duplex.s $(OUT)/test-audio $(OUT)/twin-audio-inventory $(OUT)/twin-duplex-check $(OUT)/twin-native-duplex
	$(OUT)/test-stall
	$(OUT)/test-audio
	$(OUT)/test-native-probe
	$(OUT)/test-duplex-pair
	$(OUT)/test-resources
	$(OUT)/test-registration
	$(OUT)/test-receive rx_capture_layout.txt ../private/init/octo-dsp-handshake-private.aplo2 ../private/init/twin-boot-and-dsp-private.aplo2
	$(OUT)/test-transport ../private/init/octo-dsp-handshake-private.aplo2
	$(OUT)/test-transport ../private/init/octo-distressor-load-prefix.private.aplo2
	$(OUT)/test-transport ../private/init/octo-distressor-synthetic-audio.private.aplo2
	python3 verify_abi.py "$(STOCK)" $(OUT)/octo_board.s $(OUT)/stock_receive.s $(OUT)/usb-provider.o $(OUT)/twin_audio_usb.s $(OUT)/twin_mixer.s $(OUT)/twin_duplex.s
hardware: all
	$(OUT)/inventory octo
	$(OUT)/inventory twin
	$(OUT)/system-inventory --verify-octo

# Link against the exact M4 boot collection already staged in this workspace.
# This target has no load or install action.
.PHONY: check-link
FIXTURE := $(OUT)/UsbProvider.kext/Contents
KHDR := $(SDK)/System/Library/Frameworks/Kernel.framework/Headers
$(OUT)/module-link-test.o: link-test/module.c | $(OUT)
	$(CC) $(KERNEL) -DKERNEL -DKERNEL_EXTENSION -isystem "$(KHDR)" -c $< -o $@
$(FIXTURE)/MacOS/UsbProvider: $(OUT)/module-link-test.o $(OUT)/usb-provider.o link-test/Info.plist
	mkdir -p $(FIXTURE)/MacOS
	cp link-test/Info.plist $(FIXTURE)/Info.plist
	xcrun ld -arch arm64e -kext -undefined dynamic_lookup -platform_version macos 11.0 15.5 -o $@ $(OUT)/module-link-test.o $(OUT)/usb-provider.o
$(OUT)/check-collection: link-test/check.m link-test/kernel_collection_builder.h | $(OUT)
	$(CC) -Wall -Wextra -Werror -fobjc-arc $< -framework Foundation -lKernelCollectionBuilder -o $@
check-link: check-stock $(FIXTURE)/MacOS/UsbProvider $(OUT)/check-collection
	lipo "$(STOCK)" -thin arm64e -output $(OUT)/UAD2System.arm64e
	$(OUT)/check-collection $(OUT)/board-boot.kc $(OUT)/actual-provider.kc originals/UAD2System.kext $(OUT)/UAD2System.arm64e $(OUT)/UsbProvider.kext $(FIXTURE)/MacOS/UsbProvider
	xcrun otool -l $(OUT)/actual-provider.kc | awk '/entry_id / { print $$2; seen[$$2]=1 } END { exit !(seen["com.uaudio.driver.UAD2System"] && seen["local.research.UADUSBProvider"]) }'

.PHONY: stage
$(OUT)/research-module.o: research/module.c | $(OUT)
	$(CC) $(KERNEL) -DKERNEL -DKERNEL_EXTENSION -isystem "$(KHDR)" -c $< -o $@
$(OUT)/UADUSBProvider: $(OUT)/research-module.o $(OUT)/usb-provider.o
	xcrun ld -arch arm64e -kext -undefined dynamic_lookup -platform_version macos 15.5 15.5 -o $@ $^ "$(SDK)/usr/lib/libkmod.a"
stage: check check-link $(OUT)/UADUSBProvider
	python3 research/stage.py
	kmutil print-diagnostics -a arm64e -B "$(abspath $(OUT))/board-boot.kc" -A "$(abspath $(OUT))/stage/research.kc" -r "$(abspath $(OUT))/stage" -p "$(abspath $(OUT))/stage/UADUSBProvider.kext" -p "$(abspath $(OUT))/stage/UAD2System.kext" >$(OUT)/staged-dependencies.log 2>&1
	@awk '/Dependencies: OK/{deps++} /Authenticating extension failed/{print} END{print deps, "resolved kext dependency sets"; exit (deps != 2)}' $(OUT)/staged-dependencies.log

$(OUT)/audio_%.o: %.c usb_device.h usb_registry.h | $(OUT)
	$(CC) $(WARN) -std=c11 -c $< -o $@
$(OUT)/twin-audio-inventory: twin_audio_inventory.cpp twin_audio.cpp twin_audio.hpp twin_packets.h stock_provider.hpp $(OUT)/audio_usb_registry.o $(OUT)/audio_usb_device.o
	$(CXX) $(WARN) -std=c++17 -Wl,-dead_strip twin_audio_inventory.cpp twin_audio.cpp $(OUT)/audio_usb_registry.o $(OUT)/audio_usb_device.o $(IO) -o $@

$(OUT)/twin_audio.kernel.o: twin_audio.hpp twin_packets.h
$(OUT)/twin-duplex-check: twin_duplex_check.c usb_device.h twin_packets.h | $(OUT)
	$(CC) $(WARN) -std=c11 $< $(IO) -o $@

$(OUT)/twin_audio_usb.s $(OUT)/twin_mixer.s $(OUT)/twin_duplex.s: $(OUT)/%.s: %.cpp twin_audio_usb.hpp twin_audio.hpp twin_mixer.hpp twin_duplex.hpp twin_packets.h stock_provider.hpp
	$(CXX) $(KCXX) -Wno-deprecated-declarations -DKERNEL -DKERNEL_EXTENSION -isystem "$(KHDR)" -S $< -o $@
$(OUT)/test-audio: test_audio.cpp twin_audio.cpp twin_audio.hpp twin_packets.h stock_provider.hpp | $(OUT)
	$(CXX) $(WARN) -std=c++17 -fsanitize=undefined,address -Wl,-dead_strip test_audio.cpp twin_audio.cpp -o $@
$(OUT)/twin-native-duplex: twin_native_duplex.c twin_packets.h | $(OUT)
	$(CC) $(WARN) -std=c11 $< -framework CoreAudio $(IO) -o $@

$(OUT)/test-native-probe: test_native_probe.c twin_native_duplex.c twin_packets.h | $(OUT)
	$(CC) $(WARN) -std=c11 -fsanitize=address,undefined $< -framework CoreAudio $(IO) -o $@

$(OUT)/twin_duplex.kernel.o $(OUT)/twin_duplex.s: twin_duplex_pair.inc
$(OUT)/test-duplex-pair: test_duplex_pair.cpp twin_duplex_pair.inc twin_packets.h | $(OUT)
	$(CXX) $(WARN) -std=c++17 -isystem $(SDK)/usr/include/c++/v1 -fsanitize=address,undefined $< -o $@

$(OUT)/twin_duplex.kernel.o $(OUT)/twin_duplex.s: twin_stall.hpp twin_duplex.hpp
$(OUT)/twin-stall-read: twin_stall_read.cpp twin_stall.hpp | $(OUT)
	$(CXX) $(WARN) -std=c++17 $< $(IO) -o $@
$(OUT)/test-stall: test_stall.cpp twin_stall.hpp | $(OUT)
	$(CXX) $(WARN) -std=c++17 -fsanitize=address,undefined $< -o $@
