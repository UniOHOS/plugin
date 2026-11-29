# SPDX-License-Identifier: GPL-2.0-or-later
CC ?= clang
SINK ?= xring-o1
CFLAGS_EXTRA ?=
LDFLAGS_EXTRA ?=

BUILD_DIR ?= build/$(SINK)

COMMON_INC := -Icompat -Ithird_party/libreelec-cb1/src -Iinclude
COMMON_WARN := -std=c11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-missing-field-initializers
COMMON_FLAGS := $(COMMON_WARN) -D_GNU_SOURCE -fno-ident $(COMMON_INC)
SEC_LDFLAGS := -Wl,-z,noexecstack -Wl,-z,relro,-z,now $(LDFLAGS_EXTRA)

UPSTREAM_SRCS := \
	third_party/libreelec-cb1/src/dvbridge_core.c \
	third_party/libreelec-cb1/src/dvbridge_policy.c \
	third_party/libreelec-cb1/src/cb1_circuit.c \
	third_party/libreelec-cb1/src/cb1_cmv40.c \
	third_party/libreelec-cb1/src/cb1_master_ipt.c \
	third_party/libreelec-cb1/src/cb1_master_reference.c

COMPAT_SRCS := \
	compat/cb1_compat_runtime.c

CORE_SRCS := \
	src/core/cb1_fel_engine.c \
	src/core/cb1_glsl_gen.c \
	src/core/cb1_rpu_parser.c

ifeq ($(SINK),xring-o1)
SINK_SRCS := src/sinks/xring-o1/xring_hdr_sink.c
SINK_DEFS := -DUNIOHOS_CB1_ENABLE_XRING_SINK=1
VERSION_MAP := src/libuniohos_cb1_hdr_xring.map
else ifeq ($(SINK),generic)
SINK_SRCS :=
SINK_DEFS := -DUNIOHOS_CB1_ENABLE_XRING_SINK=0
VERSION_MAP := src/libuniohos_cb1_hdr_generic.map
else
$(error Unsupported SINK=$(SINK); expected generic or xring-o1)
endif

ALL_CFLAGS := $(COMMON_FLAGS) $(SINK_DEFS) $(CFLAGS_EXTRA)
LIB_SRCS := $(UPSTREAM_SRCS) $(COMPAT_SRCS) $(CORE_SRCS) $(SINK_SRCS)
DSO_SRCS := $(LIB_SRCS) src/core/cb1_cfi_stub.c

SHARED_LIB := $(BUILD_DIR)/libuniohos_cb1_hdr.so
CLI_BIN := $(BUILD_DIR)/uniohos_cb1_hdr_cli

.PHONY: all test test-sanitizers clean

all: $(SHARED_LIB) $(CLI_BIN)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(SHARED_LIB): $(DSO_SRCS) $(VERSION_MAP) | $(BUILD_DIR)
	$(CC) $(ALL_CFLAGS) -O2 -fPIC -shared \
		-Wl,-soname,libuniohos_cb1_hdr.so \
		-Wl,--version-script=$(VERSION_MAP) \
		$(SEC_LDFLAGS) \
		$(DSO_SRCS) -lm -lpthread -o $@

$(CLI_BIN): $(LIB_SRCS) src/cli/cb1_hdr_cli.c | $(BUILD_DIR)
	$(CC) $(ALL_CFLAGS) -O2 -fPIE -pie $(SEC_LDFLAGS) \
		$(LIB_SRCS) src/cli/cb1_hdr_cli.c -lm -lpthread -o $@

test: $(CLI_BIN) | $(BUILD_DIR)
	$(CC) $(ALL_CFLAGS) -O2 -pthread $(LIB_SRCS) tests/test_cb1_generic_core.c -lm -lpthread -o $(BUILD_DIR)/test_cb1_generic_core
	./$(BUILD_DIR)/test_cb1_generic_core
ifeq ($(SINK),xring-o1)
	$(CC) $(ALL_CFLAGS) -O2 -pthread $(LIB_SRCS) tests/test_cb1_hdr_host.c -lm -lpthread -o $(BUILD_DIR)/test_cb1_hdr_host
	$(CC) $(ALL_CFLAGS) -O2 -pthread $(LIB_SRCS) tests/test_cb1_profiles_rpu.c -lm -lpthread -o $(BUILD_DIR)/test_cb1_profiles_rpu
	./$(BUILD_DIR)/test_cb1_hdr_host
	./$(BUILD_DIR)/test_cb1_profiles_rpu
endif
	./$(CLI_BIN) --version
	./$(CLI_BIN) --self-test --width 128 --height 64
	./$(CLI_BIN) --dump-glsl fel | grep -q "#version 310 es"
	./$(CLI_BIN) --dump-glsl pack | grep -q "cb1_embed_bit"

test-sanitizers: | $(BUILD_DIR)
	$(CC) $(ALL_CFLAGS) -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all -pthread \
		$(LIB_SRCS) tests/test_cb1_generic_core.c -lm -lpthread -o $(BUILD_DIR)/test_cb1_generic_core_asan
	$(CC) $(ALL_CFLAGS) -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all \
		$(LIB_SRCS) src/cli/cb1_hdr_cli.c -lm -lpthread -o $(BUILD_DIR)/uniohos_cb1_hdr_cli_asan
	ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" ./$(BUILD_DIR)/test_cb1_generic_core_asan
	ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" ./$(BUILD_DIR)/uniohos_cb1_hdr_cli_asan --self-test --width 128 --height 64
ifeq ($(SINK),xring-o1)
	$(CC) $(ALL_CFLAGS) -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all -pthread \
		$(LIB_SRCS) tests/test_cb1_hdr_host.c -lm -lpthread -o $(BUILD_DIR)/test_cb1_hdr_host_asan
	$(CC) $(ALL_CFLAGS) -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all -pthread \
		$(LIB_SRCS) tests/test_cb1_profiles_rpu.c -lm -lpthread -o $(BUILD_DIR)/test_cb1_profiles_rpu_asan
	ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" ./$(BUILD_DIR)/test_cb1_hdr_host_asan
	ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" ./$(BUILD_DIR)/test_cb1_profiles_rpu_asan
	$(CC) $(ALL_CFLAGS) -O1 -g -fno-omit-frame-pointer -fPIE -pie -fsanitize=thread -pthread \
		$(LIB_SRCS) tests/test_cb1_hdr_host.c -lm -lpthread -o $(BUILD_DIR)/test_cb1_hdr_host_tsan
	$(CC) $(ALL_CFLAGS) -O1 -g -fno-omit-frame-pointer -fPIE -pie -fsanitize=thread -pthread \
		$(LIB_SRCS) tests/test_cb1_profiles_rpu.c -lm -lpthread -o $(BUILD_DIR)/test_cb1_profiles_rpu_tsan
	TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1" ./$(BUILD_DIR)/test_cb1_hdr_host_tsan
	TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1" ./$(BUILD_DIR)/test_cb1_profiles_rpu_tsan
endif

clean:
	python3 -c 'import pathlib, shutil; p = pathlib.Path("build"); shutil.rmtree(p) if p.exists() else None'
