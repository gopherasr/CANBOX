# Astra H CAN box firmware.
#
#   make                  firmware and sniffer for the target (needs arm-none-eabi-gcc)
#   make test             portable logic on the build machine (needs gcc)
#   make check-port       compile and link-check the port with the host compiler
#   make test-swd         the Arduino programmer against a simulated chip (needs gcc)
#   make size             flash and RAM use
#
# Options:
#   BOARD=hiworld_op01    a directory under firmware/boards/
#   PORT=stm32f103        a directory under firmware/ports/
#   UNVERIFIED=1          compile even though board.h pins are still unverified.
#                         For compile checks only: do not flash such a build.

BOARD ?= hiworld_op01
PORT  ?= stm32f103
BUILD ?= build

CROSS   ?= arm-none-eabi-
CC       = $(CROSS)gcc
OBJCOPY  = $(CROSS)objcopy
SIZE     = $(CROSS)size
HOSTCC  ?= gcc

FW := firmware

# Portable sources: no register access and no MCU knowledge.
CORE_SRC := \
	$(FW)/core/can_timing.c \
	$(FW)/core/candump_format.c \
	$(FW)/vehicle/astra_h/astra_h.c \
	$(FW)/vehicle/astra_h/astra_h_signals.c \
	$(FW)/vehicle/astra_h/astra_h_display.c \
	$(FW)/headunit/hiworld/hiworld.c \
	$(FW)/headunit/hiworld/hiworld_frame.c \
	$(FW)/headunit/raise/raise.c \
	$(FW)/app/app.c

INCLUDES := \
	-I$(FW)/hal -I$(FW)/core -I$(FW)/vehicle -I$(FW)/vehicle/astra_h \
	-I$(FW)/headunit -I$(FW)/headunit/hiworld -I$(FW)/headunit/raise -I$(FW)/app

PORT_SRC := $(wildcard $(FW)/ports/$(PORT)/*.c)
PORT_INC := -I$(FW)/ports/$(PORT) -I$(FW)/boards/$(BOARD)
LDSCRIPT := $(FW)/ports/$(PORT)/linker.ld

ifeq ($(UNVERIFIED),1)
BOARD_FLAGS := -DBOARD_ALLOW_UNVERIFIED_PINOUT
endif

# -fno-tree-loop-distribute-patterns stops GCC turning the loops inside our own
# memcpy and memset into calls to themselves.
COMMON_CFLAGS := -std=gnu11 -Os -g -Wall -Wextra -Wshadow -Wstrict-prototypes \
	-Wmissing-prototypes -ffreestanding -fno-common -ffunction-sections \
	-fdata-sections -fno-tree-loop-distribute-patterns

ARM_CFLAGS  := -mcpu=cortex-m3 -mthumb $(COMMON_CFLAGS)
ARM_LDFLAGS := -mcpu=cortex-m3 -mthumb -nostdlib -nostartfiles -Wl,--gc-sections \
	-Wl,--print-memory-usage -T$(LDSCRIPT) -lgcc

.PHONY: all firmware sniffer capture carsim uarttest pinblink test test-swd check-port size clean

all: firmware sniffer capture carsim uarttest pinblink

firmware: $(BUILD)/$(BOARD)/canbox.bin
sniffer:  $(BUILD)/$(BOARD)/sniffer.bin
capture:  $(BUILD)/$(BOARD)/capture.bin
carsim:   $(BUILD)/$(BOARD)/carsim.bin
uarttest: $(BUILD)/$(BOARD)/uarttest.bin
pinblink: $(BUILD)/$(BOARD)/pinblink.bin

ALL_SRC := $(CORE_SRC) $(PORT_SRC) $(FW)/app/main.c $(FW)/app/sniffer_main.c $(FW)/app/capture_main.c $(FW)/app/carsim_main.c $(FW)/app/uarttest_main.c $(FW)/app/pinblink_main.c
OBJ_DIR := $(BUILD)/$(BOARD)/obj
to_obj = $(patsubst %.c,$(OBJ_DIR)/%.o,$(1))

COMMON_OBJ := $(call to_obj,$(CORE_SRC) $(PORT_SRC))

$(OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(ARM_CFLAGS) $(BOARD_FLAGS) $(INCLUDES) $(PORT_INC) -MMD -MP -c $< -o $@

$(BUILD)/$(BOARD)/canbox.elf: $(COMMON_OBJ) $(call to_obj,$(FW)/app/main.c) $(LDSCRIPT)
	$(CC) $(filter %.o,$^) $(ARM_LDFLAGS) -Wl,-Map=$(@:.elf=.map) -o $@

$(BUILD)/$(BOARD)/sniffer.elf: $(COMMON_OBJ) $(call to_obj,$(FW)/app/sniffer_main.c) $(LDSCRIPT)
	$(CC) $(filter %.o,$^) $(ARM_LDFLAGS) -Wl,-Map=$(@:.elf=.map) -o $@

$(BUILD)/$(BOARD)/capture.elf: $(COMMON_OBJ) $(call to_obj,$(FW)/app/capture_main.c) $(LDSCRIPT)
	$(CC) $(filter %.o,$^) $(ARM_LDFLAGS) -Wl,-Map=$(@:.elf=.map) -o $@

$(BUILD)/$(BOARD)/carsim.elf: $(COMMON_OBJ) $(call to_obj,$(FW)/app/carsim_main.c) $(LDSCRIPT)
	$(CC) $(filter %.o,$^) $(ARM_LDFLAGS) -Wl,-Map=$(@:.elf=.map) -o $@

$(BUILD)/$(BOARD)/uarttest.elf: $(COMMON_OBJ) $(call to_obj,$(FW)/app/uarttest_main.c) $(LDSCRIPT)
	$(CC) $(filter %.o,$^) $(ARM_LDFLAGS) -Wl,-Map=$(@:.elf=.map) -o $@

$(BUILD)/$(BOARD)/pinblink.elf: $(COMMON_OBJ) $(call to_obj,$(FW)/app/pinblink_main.c) $(LDSCRIPT)
	$(CC) $(filter %.o,$^) $(ARM_LDFLAGS) -Wl,-Map=$(@:.elf=.map) -o $@

%.bin: %.elf
	$(OBJCOPY) -O binary $< $@

size: $(BUILD)/$(BOARD)/canbox.elf $(BUILD)/$(BOARD)/sniffer.elf
	$(SIZE) $^

-include $(patsubst %.o,%.d,$(call to_obj,$(ALL_SRC)))

# ---- Host tests -------------------------------------------------------------

TEST_SRC := $(wildcard tests/*.c) $(CORE_SRC) $(FW)/ports/host/hal_host.c
TEST_CFLAGS := -std=gnu11 -g -O1 -Wall -Wextra -Wshadow -Werror \
	-fsanitize=address,undefined -fno-sanitize-recover=all

test: $(BUILD)/host/run_tests
	$(BUILD)/host/run_tests

$(BUILD)/host/run_tests: $(TEST_SRC) $(wildcard tests/*.h) $(wildcard $(FW)/*/*.h) $(wildcard $(FW)/*/*/*.h)
	@mkdir -p $(dir $@)
	$(HOSTCC) $(TEST_CFLAGS) $(INCLUDES) -I$(FW)/ports/host -Itests $(TEST_SRC) -o $@

# ---- Port checks without a cross compiler -----------------------------------
#
# This is a stand-in for machines without arm-none-eabi-gcc. It type-checks the
# port, proves the conditional paths compile (the all_pins board) and pushes the
# result through the real linker script. It does NOT produce usable firmware and
# does not replace a real ARM build.

CHECK_CFLAGS := -std=gnu11 -Os -Wall -Wextra -Wshadow -Wstrict-prototypes \
	-Wmissing-prototypes -Werror -ffreestanding -fno-common -fno-pic -no-pie \
	-fno-stack-protector -fno-asynchronous-unwind-tables -ffunction-sections \
	-fdata-sections -fno-tree-loop-distribute-patterns -fcf-protection=none

check-port:
	@mkdir -p $(BUILD)/check
	$(HOSTCC) $(CHECK_CFLAGS) -DBOARD_ALLOW_UNVERIFIED_PINOUT $(INCLUDES) \
		-I$(FW)/ports/$(PORT) -I$(FW)/boards/$(BOARD) \
		$(CORE_SRC) $(PORT_SRC) $(FW)/app/main.c \
		-nostdlib -static -Wl,--gc-sections -Wl,-z,noexecstack -T$(LDSCRIPT) -o $(BUILD)/check/shipped_board.elf
	$(HOSTCC) $(CHECK_CFLAGS) $(INCLUDES) \
		-I$(FW)/ports/$(PORT) -Itests/boards/all_pins \
		$(CORE_SRC) $(PORT_SRC) $(FW)/app/sniffer_main.c \
		-nostdlib -static -Wl,--gc-sections -Wl,-z,noexecstack -T$(LDSCRIPT) -o $(BUILD)/check/all_pins.elf
	@echo "check-port: OK (type-checked and linked with the host compiler; not an ARM build)"

# ---- Arduino Uno SWD programmer ----------------------------------------------
#
# Runs the sketch's real SWD code against a simulated chip, driven by the real
# PC tool. Proves the logic against that model, not against a physical MH2103.

SWD_DIR := tools/arduino_swd
SWD_SIM := $(BUILD)/host/swd_sim

test-swd: $(SWD_SIM)
	SWD_SIM=$(abspath $(SWD_SIM)) python3 tests/swd_sim/test_swd_e2e.py

$(SWD_SIM): tests/swd_sim/sim_target.c $(SWD_DIR)/swd_core.h $(SWD_DIR)/swd_commands.h
	@mkdir -p $(dir $@)
	$(HOSTCC) -std=gnu11 -g -O1 -Wall -Wextra -Werror -Wno-unused-function \
		-fsanitize=address,undefined -fno-sanitize-recover=all -I$(SWD_DIR) $< -o $@

clean:
	rm -rf $(BUILD)
