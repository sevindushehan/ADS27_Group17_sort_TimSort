# ADS27 Group 17 - TimSort
# Required flags (brief, slide 8): g++ >= 12, -std=c++20 -O2 -Wall -Wextra -Werror

CXX      ?= g++
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude
ASANFLAGS := -std=c++20 -O1 -g -Wall -Wextra -Werror -Iinclude \
             -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all

BUILD := build
LIB_SRC := src/sort_buffer.cpp src/timsort.cpp
HEADERS := $(wildcard include/*.hpp) bench/generators.hpp

.PHONY: all test asan bench bench-quick plots clean

all: $(BUILD)/test_timsort $(BUILD)/bench

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/test_timsort: tests/test_timsort.cpp $(LIB_SRC) $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) tests/test_timsort.cpp $(LIB_SRC) -o $@

$(BUILD)/test_timsort_asan: tests/test_timsort.cpp $(LIB_SRC) $(HEADERS) | $(BUILD)
	$(CXX) $(ASANFLAGS) tests/test_timsort.cpp $(LIB_SRC) -o $@

$(BUILD)/bench: bench/bench.cpp $(LIB_SRC) $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) -Ibench bench/bench.cpp $(LIB_SRC) -o $@

# Correctness tests (optimised build)
test: $(BUILD)/test_timsort
	./$(BUILD)/test_timsort

# Same tests under AddressSanitizer (+ LeakSanitizer, UBSan): any leak or
# out-of-bounds access aborts with a non-zero exit code.
asan: $(BUILD)/test_timsort_asan
	ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 ./$(BUILD)/test_timsort_asan

# Full benchmark (1e3 .. 1e7, all distributions) -> results/bench.csv + plots
bench: $(BUILD)/bench
	bash scripts/run_benchmarks.sh

# Small benchmark for a quick check (~seconds)
bench-quick: $(BUILD)/bench
	QUICK=1 bash scripts/run_benchmarks.sh

plots:
	python3 scripts/plot.py results/bench.csv results

clean:
	rm -rf $(BUILD)
