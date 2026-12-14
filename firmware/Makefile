# Bare-metal Cortex-M4F build for Avatar EMP16 (U6: Nations N32G452RBL7)

TARGET      := emp16fw
BUILD_DIR   := build
DFP_DIR     ?= /opt/n32g45x-dfp

CC          := arm-none-eabi-gcc
OBJCOPY     := arm-none-eabi-objcopy
SIZE        := arm-none-eabi-size

CMSIS_CORE  := $(DFP_DIR)/firmware/CMSIS/core
CMSIS_DEV   := $(DFP_DIR)/firmware/CMSIS/device

C_SRCS := \
	src/main.c \
	src/adc_mux.c \
	src/config.c \
	src/encoders.c \
	src/led_buttons.c \
	src/led_rgb.c \
	src/midi_ble.c \
	src/midi_trs.c \
	src/oled.c \
	src/usb_midi.c \
	$(CMSIS_DEV)/system_n32g45x.c

ASM_SRCS := \
	$(CMSIS_DEV)/startup/startup_n32g45x_gcc.s

INCLUDES := \
	-Isrc \
	-Iinclude \
	-I$(CMSIS_CORE) \
	-I$(CMSIS_DEV) \
	-I$(DFP_DIR)/firmware/n32g45x_std_periph_driver/inc

DEFINES := \
	-DN32G45X \
	-DHSE_VALUE=8000000

MCU_FLAGS := -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard

CFLAGS := $(MCU_FLAGS) $(INCLUDES) $(DEFINES) \
	-std=c11 -O2 -g3 \
	-Wall -Wextra -Wshadow -Wno-unused-parameter \
	-ffunction-sections -fdata-sections

ASFLAGS := $(MCU_FLAGS) -g3

LDFLAGS := $(MCU_FLAGS) \
	-Tn32g452rbl7.ld \
	-Wl,--gc-sections \
	-Wl,-Map=$(BUILD_DIR)/$(TARGET).map \
	--specs=nano.specs --specs=nosys.specs

OBJS := \
	$(patsubst %.c,$(BUILD_DIR)/%.o,$(notdir $(C_SRCS))) \
	$(patsubst %.s,$(BUILD_DIR)/%.o,$(notdir $(ASM_SRCS)))

vpath %.c src $(CMSIS_DEV)
vpath %.s $(CMSIS_DEV)/startup

.PHONY: all clean

all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).bin $(BUILD_DIR)/$(TARGET).hex
	$(SIZE) $(BUILD_DIR)/$(TARGET).elf

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.s | $(BUILD_DIR)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJS) n32g452rbl7.ld
	$(CC) $(OBJS) $(LDFLAGS) -o $@

$(BUILD_DIR)/$(TARGET).bin: $(BUILD_DIR)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@

$(BUILD_DIR)/$(TARGET).hex: $(BUILD_DIR)/$(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

clean:
	rm -rf $(BUILD_DIR)
