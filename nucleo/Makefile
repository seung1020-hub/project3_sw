# Nucleo-F103RB 펌웨어 빌드 (arm-none-eabi-gcc)
# 사용: make        → build/p3_nucleo.bin, .elf, .hex
#       STM32CubeIDE: File > Import > C/C++ > Existing Code as Makefile Project (이 폴더)
TARGET  = p3_nucleo
BUILD   = build
CC      = arm-none-eabi-gcc
OBJCOPY = arm-none-eabi-objcopy
SIZE    = arm-none-eabi-size

MCU     = -mcpu=cortex-m3 -mthumb
DEFS    = -DSTM32F103xB
INC     = -Iinc -I../common -Icmsis/Include -Icmsis/Device -Ifreertos/include -Ifreertos/portable/ARM_CM3
CFLAGS  = $(MCU) $(DEFS) $(INC) -Os -g -Wall -Wextra -Wno-unused-parameter -ffunction-sections -fdata-sections -std=gnu11
LDFLAGS = $(MCU) -Tstartup/STM32F103XB_FLASH.ld --specs=nano.specs --specs=nosys.specs -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map

SRC  = $(wildcard src/*.c) ../common/p3_proto.c
SRC += freertos/tasks.c freertos/queue.c freertos/list.c freertos/timers.c freertos/event_groups.c freertos/stream_buffer.c freertos/heap_4.c freertos/portable/ARM_CM3/port.c
ASM  = startup/startup_stm32f103xb.s
OBJ  = $(addprefix $(BUILD)/,$(notdir $(SRC:.c=.o))) $(BUILD)/startup.o
VPATH = src ../common freertos freertos/portable/ARM_CM3

all: $(BUILD)/$(TARGET).bin

$(BUILD):
	mkdir -p $(BUILD)
# 헤더가 바뀌면 다시 빌드 (12/12: board.h 구조체를 바꿨는데 일부 .o가 옛 배치로 남아 값이 엉뚱하게 나옴)
$(BUILD)/%.o: %.c $(wildcard inc/*.h) ../common/p3_proto.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/startup.o: $(ASM) | $(BUILD)
	$(CC) $(MCU) -c $< -o $@
$(BUILD)/$(TARGET).elf: $(OBJ)
	$(CC) $(OBJ) $(LDFLAGS) -o $@
	$(SIZE) $@
$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@
	$(OBJCOPY) -O ihex $< $(BUILD)/$(TARGET).hex
clean:
	rm -rf $(BUILD)
.PHONY: all clean
