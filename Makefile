ifeq ($(origin CC),default)
CC := gcc
endif
CFLAGS   ?= -std=c11 -Wall -Wextra -Wpedantic -O2
CPPFLAGS += -Iinclude

BIN_DIR := bin
OBJ_DIR := build

SRCS := $(wildcard src/*.c)
OBJS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(SRCS))

ifeq ($(OS),Windows_NT)
EXE := .exe
# Web 层用 Winsock，Windows 下要显式链接；Linux 下只需要标准 socket
LDLIBS += -lws2_32
else
EXE :=
endif

TARGET      := $(BIN_DIR)/score_system$(EXE)
TEST_TARGET := $(BIN_DIR)/test_runner$(EXE)
TEST_SRCS   := tests/test_all.c $(filter-out src/main.c,$(SRCS))

all: $(TARGET)

$(TARGET): $(OBJS) | $(BIN_DIR)
	$(CC) $(OBJS) -o $@ $(LDFLAGS) $(LDLIBS)

$(OBJ_DIR)/%.o: src/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BIN_DIR) $(OBJ_DIR):
	mkdir -p $@

test: $(TEST_TARGET) | $(OBJ_DIR)
	./$(TEST_TARGET)

$(TEST_TARGET): $(TEST_SRCS) | $(BIN_DIR)
	$(CC) $(CFLAGS) $(CPPFLAGS) $^ -o $@ $(LDLIBS)

run: $(TARGET)
	./$(TARGET)

clean:
	rm -rf $(OBJ_DIR) $(BIN_DIR)

.PHONY: all test run clean
