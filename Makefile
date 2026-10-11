CC ?= gcc

# Auto-detect C23 standard flag (-std=c23 for GCC >= 14, Clang >= 18; fallback to -std=c2x for GCC 11-13)
C_STD ?= $(shell $(CC) -std=c23 -E -x c /dev/null -o /dev/null 2>/dev/null && echo -std=c23 || echo -std=c2x)
CFLAGS ?= $(C_STD) -Wall -Wextra -Werror -pedantic -D_POSIX_C_SOURCE=200809L -Iinc -MMD -MP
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

.PHONY: all debug clean test debug-test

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

debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="$(CFLAGS) $(DEBUG_FLAGS)" all

test: $(TEST_TARGET)
	@./$(TEST_TARGET)

debug-test:
	$(MAKE) clean
	$(MAKE) CFLAGS="$(CFLAGS) $(DEBUG_FLAGS)" test

$(TEST_TARGET): $(TEST_OBJ)
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -o $@ $^

clean:
	rm -rf $(BUILD_DIR) $(OBJ_DIR)

-include $(wildcard $(OBJ_DIR)/src/*.d $(OBJ_DIR)/tests/*.d)
