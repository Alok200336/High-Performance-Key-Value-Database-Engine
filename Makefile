CC ?= cc
BUILD ?= build
CPPFLAGS += -D_GNU_SOURCE -Iinclude
CFLAGS ?= -O2 -g
CFLAGS += -std=c17 -Wall -Wextra -Wpedantic -Werror -pthread
LDLIBS += -pthread
.PHONY: all test clean
all:
	@echo "Architecture milestone: no executable yet"
test: all
clean:
	rm -rf $(BUILD)
