# Regression tests for the memory the machine's battery keeps, and for what is
# kept of it in the save directory. Run by hand:
#   make check                        (Linux, MSYS2 MINGW64)
#   make check SANITIZER=address,undefined

CORE   := ../..
LRC    := $(CORE)/libretro-common
CC     ?= cc
EXE    ?=
TARGET := sram_test$(EXE)

CFLAGS ?= -O1 -g
CFLAGS += -std=gnu89 -Wall -Wdeclaration-after-statement \
          -I$(CORE)/libretro -I$(CORE)/x68k -I$(LRC)/include
ifneq ($(SANITIZER),)
CFLAGS  += -fsanitize=$(SANITIZER) -fno-omit-frame-pointer
LDFLAGS += -fsanitize=$(SANITIZER)
endif

SOURCES := sram_test.c $(CORE)/x68k/sram.c $(CORE)/libretro/diskimg.c

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(SOURCES) -o $@ $(LDFLAGS)

check: $(TARGET)
	rm -rf sram_test_tmp && mkdir sram_test_tmp
	./$(TARGET) sram_test_tmp
	rm -rf sram_test_tmp

clean:
	rm -rf $(TARGET) sram_test_tmp

.PHONY: check clean
