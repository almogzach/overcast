# Rain (working name) — generative firmware for Mutable Instruments Clouds
# (original 18HP hardware). MIT License. Build from the eurorack root, with
# Overcast's tree linked as poly4 (engines, effects, flash layout, tools):
#
#   make -f rain/makefile            -> build/rain/rain.hex / .elf
#   make -f rain/makefile wav        -> build/rain/rain.wav (audio update)

F_CRYSTAL      = 8000000L
F_CPU          = 168000000L
SYSCLOCK       = SYSCLK_FREQ_168MHz
FAMILY         = f4xx

APPLICATION_LARGE = TRUE
BOOTLOADER        = clouds_bootloader
UPLOAD_COMMAND  = upload_jtag_application

TARGET         = rain
PACKAGES       = rain \
		rain/dsp \
		poly4/dsp/dx \
		clouds/drivers \
		stmlib/dsp \
		stmlib/utils \
		stmlib/system
RESOURCES      = poly4/no_resources

TOOLCHAIN_PATH ?= /usr/

include stmlib/makefile.inc

CPPFLAGS       = -fno-exceptions -fno-rtti -std=gnu++11 -Wno-deprecated
CCFLAGS       += -fno-math-errno -mfp16-format=ieee
# Overcast's flash layout: boot stub + setup block in sector 2, firmware
# from sector 3 (the same quick-flash-compatible sector 2).
LINKER_SCRIPT  = poly4/poly4_flash.ld

FINAL_BIN      = $(BUILD_DIR)$(TARGET)_final.bin

$(FINAL_BIN): $(TARGET_BIN)
	python3 poly4/tools/finalize_bin.py $(TARGET_BIN) $(TARGET_ELF) $(FINAL_BIN)

wav: $(FINAL_BIN)
	python3 poly4/tools/qpsk_wav_encoder.py \
		-t stm32f4 -s 48000 -b 12000 -c 6000 -p 256 \
		-o $(BUILD_DIR)$(TARGET).wav $(FINAL_BIN)

upload_jtag_application: $(FINAL_BIN)
	$(BASE_JTAG_CMD) \
		-c "flash write_image erase $(FINAL_BIN) 0x08008000" \
		-c "verify_image $(FINAL_BIN) 0x08008000" \
		$(POSTLUDE)

.PHONY: wav upload_jtag_application
