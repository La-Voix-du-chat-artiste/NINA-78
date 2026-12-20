CC ?= cc
CPPFLAGS := -Iinclude $(CPPFLAGS)
CFLAGS ?= -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD_DIR := build
SOURCES := $(wildcard src/*.c)
OBJECTS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SOURCES))
TEST_BIN := $(BUILD_DIR)/test_ninaos
PONG_TEST_BIN := $(BUILD_DIR)/test_pong

.PHONY: all test clean

all: $(TEST_BIN) $(PONG_TEST_BIN)

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(TEST_BIN): $(OBJECTS) tests/test_ninaos.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(OBJECTS) tests/test_ninaos.c -o $@

$(PONG_TEST_BIN): $(BUILD_DIR)/pong.o $(BUILD_DIR)/common.o tests/test_pong.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(BUILD_DIR)/pong.o $(BUILD_DIR)/common.o tests/test_pong.c -o $@

test: $(TEST_BIN) $(PONG_TEST_BIN)
	./$(TEST_BIN)
	./$(PONG_TEST_BIN)

clean:
	rm -rf $(BUILD_DIR)
