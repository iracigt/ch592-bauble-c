TARGET:=bauble
TARGET_MCU:=CH592

all : $(TARGET).elf

ADDITIONAL_C_FILES += ble.c gatt.c ch592-rf.c aes.c smp.c ccm.c util.c

include ../ch32fun/master/ch32fun/ch32fun.mk

flash : cv_flash
clean : cv_clean

.PHONY: all flash clean
