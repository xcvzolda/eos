CROSS_COMPILE ?= riscv32-esp-elf-
CC            := $(CROSS_COMPILE)gcc
OBJCOPY       := $(CROSS_COMPILE)objcopy
SIZE          := $(CROSS_COMPILE)size
ESPTOOL       ?= esptool

TARGET        ?= firmware
BUILD_DIR     ?= build
LD_SCRIPT     ?= esp32c3_baremetal.ld
DRIVER_DIR    ?= openespc3

FLASH_MODE    ?= dio
FLASH_FREQ    ?= 80m
FLASH_SIZE    ?= 4MB

# Auto-discover all C sources in current directory and drivers in DRIVER_DIR
LOCAL_SRCS    := $(wildcard *.c)
DRIVER_SRCS   := $(wildcard $(DRIVER_DIR)/*.c)
ALL_SRCS      := $(sort $(LOCAL_SRCS) $(DRIVER_SRCS))
OBJS          := $(patsubst %.c,$(BUILD_DIR)/%.o,$(ALL_SRCS))
DEPS          := $(OBJS:.o=.d)

ARCH_FLAGS    := -march=rv32imc_zicsr_zifencei -mabi=ilp32
WARN_FLAGS    := -Wall -Wextra -Werror
FREESTAND_FLG := -ffreestanding -fno-builtin -fno-common
OPT_FLAGS     := -O2 -fdata-sections -ffunction-sections
INC_FLAGS     := -I. -I$(DRIVER_DIR)

# Optional external stack include & source lists
EXTRA_INC     ?=
EXTRA_SRCS    ?=

CFLAGS        := $(ARCH_FLAGS) $(WARN_FLAGS) $(FREESTAND_FLG) $(OPT_FLAGS) \
                 $(INC_FLAGS) $(EXTRA_INC) -MMD -MP
LDFLAGS       := $(ARCH_FLAGS) -nostdlib -Wl,--gc-sections -Wl,-Map=$(BUILD_DIR)/$(TARGET).map \
                 -T $(LD_SCRIPT)

EXTRA_OBJS    := $(patsubst %.c,$(BUILD_DIR)/%.o,$(sort $(EXTRA_SRCS)))
ALL_OBJS      := $(OBJS) $(EXTRA_OBJS)

ELF           := $(BUILD_DIR)/$(TARGET).elf
BIN           := $(BUILD_DIR)/$(TARGET).bin

.PHONY: all clean size list-srcs

all: $(BIN) size

list-srcs:
	@echo "Local C sources:  $(LOCAL_SRCS)"
	@echo "Driver C sources: $(DRIVER_SRCS)"
	@echo "Extra C sources:  $(EXTRA_SRCS)"

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(ELF): $(ALL_OBJS) $(LD_SCRIPT)
	$(CC) $(LDFLAGS) $(ALL_OBJS) -o $@

$(BIN): $(ELF)
	$(ESPTOOL) --chip esp32c3 elf2image \
		--flash-mode $(FLASH_MODE) \
		--flash-freq $(FLASH_FREQ) \
		--flash-size $(FLASH_SIZE) \
		-o $@ $<

size: $(ELF)
	$(SIZE) -A -d $<

clean:
	rm -rf $(BUILD_DIR)

-include $(DEPS)
