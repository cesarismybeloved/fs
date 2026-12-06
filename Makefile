# fs - filesystem inspector
#
# Common usage:
#   make                    build build/fs
#   make test               build and run the test suite
#   make SANITIZE=1 test    same, with AddressSanitizer and UBSan
#   make install            install to $(PREFIX)/bin (see README for Termux)
#
# Termux sets PREFIX in the environment, so `make install` targets Termux's
# prefix automatically. Override with `make PREFIX=/some/path install`.

CC ?= cc
PREFIX ?= /usr/local
OPT_FLAGS ?= -O2 -g

CSTD := -std=c11
# _XOPEN_SOURCE=700 gives POSIX.1-2008 plus XSI (realpath, faccessat, getline).
FEATURE_MACROS := -D_XOPEN_SOURCE=700 -D_FILE_OFFSET_BITS=64
WARNINGS := -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Wstrict-prototypes \
            -Wmissing-prototypes -Wformat=2

CFLAGS ?= $(OPT_FLAGS)
CFLAGS += $(CSTD) $(FEATURE_MACROS) $(WARNINGS) -Iinclude -MMD -MP
LDFLAGS ?=

ifeq ($(SANITIZE),1)
CFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined
LDFLAGS += -fsanitize=address,undefined
endif

SRC_DIR := src
TEST_DIR := tests
BUILD_DIR := build

MAIN_SRC := $(SRC_DIR)/main.c
LIB_SRCS := $(filter-out $(MAIN_SRC),$(wildcard $(SRC_DIR)/*.c))
LIB_OBJS := $(LIB_SRCS:$(SRC_DIR)/%.c=$(BUILD_DIR)/%.o)
MAIN_OBJ := $(BUILD_DIR)/main.o

TARGET := $(BUILD_DIR)/fs
TEST_TARGET := $(BUILD_DIR)/test_fs
TEST_SRC := $(TEST_DIR)/test_fs.c
TEST_OBJ := $(BUILD_DIR)/test_fs.o

.PHONY: all test install clean

all: $(TARGET)

$(TARGET): $(LIB_OBJS) $(MAIN_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^

$(TEST_TARGET): $(LIB_OBJS) $(TEST_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TEST_OBJ): $(TEST_SRC) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR):
	mkdir -p $@

test: $(TEST_TARGET)
	./$(TEST_TARGET)

install: $(TARGET)
	install -d "$(DESTDIR)$(PREFIX)/bin"
	install -m 755 $(TARGET) "$(DESTDIR)$(PREFIX)/bin/fs"

clean:
	rm -rf $(BUILD_DIR)

-include $(wildcard $(BUILD_DIR)/*.d)
