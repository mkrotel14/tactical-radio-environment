BUILD_DIR ?= build
CXXFLAGS ?= -O2 -Wall -Wextra -Wpedantic
CORE := ../../ACRE2Core

DSP_HEADERS := $(addprefix $(CORE)/,RadioVoice.h AudioDsp.h HrtfData.h)
DSP_OBJECTS := $(addprefix $(BUILD_DIR)/,RadioVoice.o AudioDsp.o HrtfData.o)
LIB := $(BUILD_DIR)/libstonks_audio_tick.a
HEADSET_LIB := $(BUILD_DIR)/libstonks_headset_checkpoint.a

.PHONY: all test test-tick test-replay test-headset
all: $(LIB) $(HEADSET_LIB)

test: test-tick test-replay test-headset

test-tick: $(BUILD_DIR)/audio_tick_test
	$<

test-replay: $(BUILD_DIR)/radio_voice_replay_test
	$<

test-headset: $(BUILD_DIR)/headset_checkpoint_test
	$<

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/AudioTick.o: AudioTick.cpp AudioTick.h | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -c $< -o $@

$(BUILD_DIR)/HeadsetCheckpoint.o: HeadsetCheckpoint.cpp HeadsetCheckpoint.h AudioTick.h $(DSP_HEADERS) | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -I$(CORE) -c $< -o $@

$(DSP_OBJECTS): $(BUILD_DIR)/%.o: $(CORE)/%.cpp $(DSP_HEADERS) | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -c $< -o $@

$(LIB): $(BUILD_DIR)/AudioTick.o
	$(AR) rcs $@ $^

$(HEADSET_LIB): $(BUILD_DIR)/HeadsetCheckpoint.o $(DSP_OBJECTS)
	$(AR) rcs $@ $^

$(BUILD_DIR)/audio_tick_test: tests/audio_tick_test.cpp AudioTick.h $(LIB)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -UNDEBUG -I. $< $(LIB) $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD_DIR)/radio_voice_replay_test: tests/radio_voice_replay_test.cpp AudioTick.h $(LIB) $(DSP_OBJECTS) $(DSP_HEADERS)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -UNDEBUG -I. -I$(CORE) $(LDFLAGS) -o $@ $< $(DSP_OBJECTS) $(LIB) $(LDLIBS)

$(BUILD_DIR)/headset_checkpoint_test: tests/headset_checkpoint_test.cpp HeadsetCheckpoint.h AudioTick.h $(DSP_HEADERS) $(HEADSET_LIB) $(LIB)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -UNDEBUG -I. -I$(CORE) $(LDFLAGS) -o $@ $< $(HEADSET_LIB) $(LIB) $(LDLIBS)
