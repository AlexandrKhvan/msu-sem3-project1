CC ?= gcc
CFLAGS ?= -std=c23 -Wall -Wextra -Werror -pedantic -D_POSIX_C_SOURCE=200809L -Iinc
DEBUG_FLAGS = -g3 -O0 -fsanitize=address,undefined -fno-omit-frame-pointer

OBJ_DIR ?= obj
BUILD_DIR ?= build
TARGET = $(BUILD_DIR)/mysh
TEST_TARGET = $(BUILD_DIR)/test_runner

SRC = $(wildcard src/*.c)
OBJ = $(patsubst src/%.c, $(OBJ_DIR)/src/%.o, $(SRC))

TEST_SRC = $(wildcard tests/*.c) $(filter-out src/main.c, $(SRC))
TEST_OBJ = $(patsubst tests/%.c, $(OBJ_DIR)/tests/%.o, $(filter tests/%, $(TEST_SRC))) \
           $(patsubst src/%.c, $(OBJ_DIR)/src/%.o, $(filter src/%, $(TEST_SRC)))

.PHONY: all debug clean test

all: $(TARGET)

$(TARGET): $(OBJ)
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -o $@ $^

$(OBJ_DIR)/src/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/tests/%.o: tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

debug: CFLAGS += $(DEBUG_FLAGS)
debug: clean $(TARGET)

test: $(TEST_TARGET)
	@./$(TEST_TARGET)

$(TEST_TARGET): $(TEST_OBJ)
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -o $@ $^

clean:
	rm -rf $(BUILD_DIR) $(OBJ_DIR)
