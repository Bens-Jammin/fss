# Name of your final program
TARGET = fss.exe
# Static library that the Rust frontend links against
LIB = libfssbackend.a

# Rust workspace
APPS_DIR = apps
TUI_BIN_NAME = fss_tui
CLI_BIN_NAME = fss_cli
CARGO = cargo

CPP_DIR   = engine/src
TESTS_DIR = engine/tests
BENCH_DIR = engine/benchmark

CXX = g++
CXXFLAGS = -std=c++20 -Wall -Wextra -I$(CPP_DIR) -Iengine/include
LDLIBS = -lsqlite3

BUILD_DIR = build

SRC_CPPS = $(wildcard $(CPP_DIR)/*.cpp)
APP_OBJS = $(patsubst $(CPP_DIR)/%.cpp,$(BUILD_DIR)/%.o,$(SRC_CPPS))
LIB_OBJS = $(filter-out $(BUILD_DIR)/main.o, $(APP_OBJS))

TEST_SRCS = $(wildcard $(TESTS_DIR)/*.cpp)

TARGET_PATH      = $(BUILD_DIR)/$(TARGET)
LIB_PATH         = $(BUILD_DIR)/$(LIB)
TEST_RUNNER_PATH = $(BUILD_DIR)/test_runner.exe
BENCH_PATH       = $(BUILD_DIR)/benchmark.exe

BENCH_SRCS = $(wildcard $(BENCH_DIR)/*.cpp)

ifeq ($(OS),Windows_NT)
    RUN_CMD      = .\$(TARGET_PATH)
    RUN_BENCH_CMD = .\$(BENCH_PATH)
    TUI_BIN      = $(APPS_DIR)\target\release\$(TUI_BIN_NAME).exe
    CLI_BIN      = $(APPS_DIR)\target\release\$(CLI_BIN_NAME).exe
else
    RUN_CMD      = ./$(TARGET_PATH)
    RUN_BENCH_CMD = ./$(BENCH_PATH)
    TUI_BIN      = $(APPS_DIR)/target/release/$(TUI_BIN_NAME)
    CLI_BIN      = $(APPS_DIR)/target/release/$(CLI_BIN_NAME)
endif

CLEAN_CMD = rm -rf $(BUILD_DIR)

# ---------------- makeci wrapper ----------------
# Pipes build/test output through makeci.py for a CI-style pipeline view.
# Binaries (run, run-tui, ...) are executed directly afterwards so they keep the terminal.
# Skip with: make NOCI=1 <target>
PYTHON ?= python3
MAKECI ?= ../tui-ci/makeci.py

define NL


endef
EXEC_all       = $(RUN_CMD)
EXEC_run       = $(RUN_CMD)
EXEC_run-bench = $(RUN_BENCH_CMD)
EXEC_run-tui   = $(TUI_BIN)
EXEC_run-cli   = $(CLI_BIN)

# Only use the pipeline view if the script and python are actually available;
# otherwise fall back to plain make so the build never depends on it.
HAVE_CI := $(and $(wildcard $(MAKECI)),$(shell command -v $(PYTHON) 2>/dev/null))

ifeq ($(or $(INNER),$(NOCI),$(filter help,$(MAKECMDGOALS)),$(if $(HAVE_CI),,1)),)

GOALS    := $(or $(MAKECMDGOALS),all)
CI_GOALS := $(strip $(patsubst all,build test,$(patsubst run,build test,$(patsubst run-bench,bench,$(patsubst run-tui,tui,$(patsubst run-cli,cli,$(GOALS)))))))

.PHONY: __ci $(GOALS)

__ci:
	@$(PYTHON) $(MAKECI) -- $(MAKE) INNER=1 --no-print-directory $(CI_GOALS)
	$(foreach g,$(GOALS),$(EXEC_$(g))$(NL))

$(GOALS): __ci
	@:

else

.PHONY: all build test run clean lib bench run-bench rust-tui rust-cli tui cli run-tui run-cli help

all: build test run

build: $(TARGET_PATH)

$(TARGET_PATH): $(APP_OBJS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(APP_OBJS) -o $@ $(LDLIBS)

test: $(TEST_RUNNER_PATH)
	./$(TEST_RUNNER_PATH) -s

$(TEST_RUNNER_PATH): $(LIB_OBJS) $(TEST_SRCS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(TESTS_DIR) $(LIB_OBJS) $(TEST_SRCS) -o $@ $(LDLIBS)

run: build test
	$(RUN_CMD)

$(BUILD_DIR)/%.o: $(CPP_DIR)/%.cpp
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

lib: $(LIB_PATH)

$(LIB_PATH): $(LIB_OBJS)
	@mkdir -p $(BUILD_DIR)
	ar rcs $@ $(LIB_OBJS)

bench: $(BENCH_PATH)

$(BENCH_PATH): $(LIB_OBJS) $(BENCH_SRCS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(LIB_OBJS) $(BENCH_SRCS) -o $@ $(LDLIBS)

run-bench: bench
	$(RUN_BENCH_CMD)

# Build individual frontends (sys build.rs pulls in the C++ lib itself)
rust-tui: lib
	cd $(APPS_DIR) && $(CARGO) build --release -p $(TUI_BIN_NAME)

rust-cli: lib
	cd $(APPS_DIR) && $(CARGO) build --release -p $(CLI_BIN_NAME)

tui: rust-tui
run-tui: tui
	$(TUI_BIN)

cli: rust-cli
run-cli: cli
	$(CLI_BIN)

clean:
	$(CLEAN_CMD)
	cd $(APPS_DIR) && $(CARGO) clean

help:
	@echo "make            - build, test, run C++ standalone (default)"
	@echo "make build      - build C++ standalone binary only"
	@echo "make test       - build and run the doctest test runner"
	@echo "make lib        - build libfssbackend.a only"
	@echo "make bench      - build the C++ benchmark driver"
	@echo "make run-bench  - build and run the C++ benchmark driver"
	@echo "make tui        - build the Rust TUI frontend"
	@echo "make run-tui    - build and run the Rust TUI frontend"
	@echo "make cli        - build the Rust CLI frontend"
	@echo "make run-cli    - build and run the Rust CLI frontend"
	@echo "make clean      - clean C++ and Rust build artifacts"
	@echo "make NOCI=1 ... - skip the makeci pipeline view"

endif