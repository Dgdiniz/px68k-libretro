# Regression tests for the disk images held in memory and what is kept of the
# writes on them. Run by hand:
#   make check                        (Linux, MSYS2 MINGW64)
#   make check SANITIZER=address,undefined

CORE   := ../..
LRC    := $(CORE)/libretro-common
CC     ?= cc
EXE    ?=
TARGET := diskimg_test$(EXE)

CFLAGS ?= -O1 -g
CFLAGS += -std=gnu89 -Wall -Wdeclaration-after-statement \
          -I$(CORE)/libretro -I$(CORE)/x68k -I$(LRC)/include
ifneq ($(SANITIZER),)
CFLAGS  += -fsanitize=$(SANITIZER) -fno-omit-frame-pointer
LDFLAGS += -fsanitize=$(SANITIZER)
endif

SOURCES := diskimg_test.c $(CORE)/libretro/diskimg.c

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(SOURCES) -o $@ $(LDFLAGS)

check: $(TARGET)
	rm -rf diskimg_test_tmp && mkdir diskimg_test_tmp
	./$(TARGET) diskimg_test_tmp
	rm -rf diskimg_test_tmp

clean:
	rm -rf $(TARGET) diskimg_test_tmp

.PHONY: check clean
