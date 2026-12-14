CC ?= cc
BUILD ?= build
UNAME_S := $(shell uname -s)
CPPFLAGS += -Iinclude
ifeq ($(UNAME_S),Darwin)
CPPFLAGS += -D_DARWIN_C_SOURCE
SAN_CFLAGS :=
SAN_LDFLAGS :=
else
CPPFLAGS += -D_GNU_SOURCE
SAN_CFLAGS := -fno-pie
SAN_LDFLAGS := -no-pie
endif
ifeq ($(PORTABLE),1)
CPPFLAGS += -DDB_PORTABLE_IO=1
endif
CFLAGS ?= -O2 -g
CFLAGS += -std=c17 -Wall -Wextra -Wpedantic -Werror -pthread
LDLIBS += -pthread
CORE := src/network/protocol.c src/memory/allocator.c src/indexing/hash_table.c src/commands/commands.c src/storage/lsm_tree.c src/storage/memtable.c src/storage/wal.c src/storage/sstable.c src/storage/bloom_filter.c src/utils/checksum.c src/distributed/cluster.c src/distributed/consistent_hash.c src/network/tcp.c
SERVER := src/main.c src/server/server.c src/server/connection.c src/concurrency/thread_pool.c src/utils/config.c
CLIENT := src/network/client.c src/network/tcp.c src/network/protocol.c
HEADERS := $(wildcard include/*.h)
.PHONY: all test clean sanitize
all: $(BUILD)/distributed-db $(BUILD)/db-cli
$(BUILD):
	mkdir -p $@
$(BUILD)/distributed-db: $(CORE) $(SERVER) $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CORE) $(SERVER) -o $@ $(LDFLAGS) $(LDLIBS)
$(BUILD)/db-cli: $(CLIENT) $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CLIENT) -o $@ $(LDFLAGS) $(LDLIBS)
$(BUILD)/unit: tests/unit/test_core.c $(CORE) $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/unit/test_core.c $(CORE) -o $@ $(LDFLAGS) $(LDLIBS)
test: all $(BUILD)/unit storage-test cluster-test
	$(BUILD)/unit
	python3 tests/integration/test_server.py $(BUILD)/distributed-db $(BUILD)/db-cli
sanitize:
	$(MAKE) BUILD=build-san CFLAGS="-O1 -g -std=c17 -Wall -Wextra -Wpedantic -Werror -pthread -fsanitize=address,undefined -fno-omit-frame-pointer $(SAN_CFLAGS)" LDFLAGS="-fsanitize=address,undefined $(SAN_LDFLAGS)" test
clean:
	rm -rf $(BUILD)
.PHONY: benchmarks
benchmarks: $(BUILD)/db-bench $(BUILD)/allocator-bench
$(BUILD)/db-bench: benchmarks/benchmark.c src/network/tcp.c src/network/protocol.c $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) benchmarks/benchmark.c src/network/tcp.c src/network/protocol.c -o $@ $(LDFLAGS) $(LDLIBS)
$(BUILD)/allocator-bench: benchmarks/allocator_bench.c src/memory/allocator.c $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) benchmarks/allocator_bench.c src/memory/allocator.c -o $@ $(LDFLAGS) $(LDLIBS)
$(BUILD)/storage-unit: tests/unit/test_storage.c $(CORE) $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/unit/test_storage.c $(CORE) -o $@ $(LDFLAGS) $(LDLIBS)
.PHONY: storage-test
storage-test: all $(BUILD)/storage-unit
	$(BUILD)/storage-unit
	python3 tests/storage/test_recovery.py $(BUILD)/distributed-db
$(BUILD)/ring-unit: tests/unit/test_ring.c src/distributed/consistent_hash.c $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/unit/test_ring.c src/distributed/consistent_hash.c -o $@ $(LDFLAGS) $(LDLIBS)
.PHONY: cluster-test
cluster-test: all $(BUILD)/ring-unit
	$(BUILD)/ring-unit
	python3 tests/distributed/test_cluster.py $(BUILD)/distributed-db
.PHONY: stress-test profile
stress-test: all
	python3 tests/stress/test_interruption.py $(BUILD)/distributed-db
profile: all benchmarks
	python3 benchmarks/profile.py

# Exercise the exact portable worker/accept/signal paths on Linux, too.
.PHONY: portable-test
portable-test:
	$(MAKE) BUILD=build-portable PORTABLE=1 test stress-test
