BUILD_DIR ?= build
WINECXX ?= wineg++
CXXFLAGS ?= -O2 -Wall -Wextra -Wpedantic

.PHONY: all smoke
all: $(BUILD_DIR)/tre-game-bridge.exe $(BUILD_DIR)/tre-game-bridge.exe.so

smoke: all $(BUILD_DIR)/smoke-peer.exe $(BUILD_DIR)/smoke-peer.exe.so
	python3 smoke.py "$(BUILD_DIR)"

$(BUILD_DIR):
	mkdir -p "$@"

$(BUILD_DIR)/tre-game-bridge.exe $(BUILD_DIR)/tre-game-bridge.exe.so &: bridge.cpp | $(BUILD_DIR)
	$(WINECXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -o "$(BUILD_DIR)/tre-game-bridge.exe" $< $(LDFLAGS) -ladvapi32

$(BUILD_DIR)/smoke-peer.exe $(BUILD_DIR)/smoke-peer.exe.so &: smoke_peer.cpp | $(BUILD_DIR)
	$(WINECXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -o "$(BUILD_DIR)/smoke-peer.exe" $< $(LDFLAGS)
