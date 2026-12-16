# Stand-in for the TeamSpeak client that loads the plugin DLL, used by test_e2e.py
add_executable(ts_host ts_host.cpp)
target_include_directories(ts_host PRIVATE ${PROJECT_SOURCE_DIR}/src/ACRE2TS/inc)
target_compile_features(ts_host PRIVATE cxx_std_17)
set_target_properties(ts_host PROPERTIES FOLDER Tests)

# Audio checks and offline rendering of TRE's audio processing (shares the code with the TeamSpeak plugin)
set(ACRE_NAME "tre_audio_lab")
acre_set_linker_options()
add_executable(tre_audio_lab tre_audio_lab.cpp)
target_link_libraries(tre_audio_lab ACRE2Core ACRE2Shared)
target_compile_features(tre_audio_lab PRIVATE cxx_std_17)
set_target_properties(tre_audio_lab PROPERTIES FOLDER Tests)

# Manual check of the radio background's game sound capture (needs a sound device; not in run_tests.py)
add_executable(tre_capture_test tre_capture_test.cpp)
target_link_libraries(tre_capture_test ACRE2Core ACRE2Shared)
target_compile_features(tre_capture_test PRIVATE cxx_std_17)
set_target_properties(tre_capture_test PROPERTIES FOLDER Tests)

# How the TeamSpeak plugin shows who has TRE (info panel and channel check)
add_executable(tre_presence_test tre_presence_test.cpp)
target_include_directories(tre_presence_test PRIVATE ${PROJECT_SOURCE_DIR}/src/ACRE2Shared)
target_compile_features(tre_presence_test PRIVATE cxx_std_17)
set_target_properties(tre_presence_test PROPERTIES FOLDER Tests)

# Plugin commands from other TeamSpeak clients and messages with missing parameters (ACRE2Shared)
set(ACRE_NAME "tre_message_test")
acre_set_linker_options()
add_executable(tre_message_test tre_message_test.cpp)
target_link_libraries(tre_message_test ACRE2Shared)
target_compile_features(tre_message_test PRIVATE cxx_std_17)
set_target_properties(tre_message_test PROPERTIES FOLDER Tests)

# TRE's radio propagation model against values worked out from the ITU-R Recommendations, and a range table
add_executable(tre_propagation_test tre_propagation_test.cpp ${PROJECT_SOURCE_DIR}/src/ACRE2Arma/signal/models/propagation_core.cpp)
target_include_directories(tre_propagation_test PRIVATE ${PROJECT_SOURCE_DIR}/src/ACRE2Arma/signal/models)
target_compile_features(tre_propagation_test PRIVATE cxx_std_17)
set_target_properties(tre_propagation_test PROPERTIES FOLDER Tests)

# Jamming (issue #15) on top of the propagation model: noise floor maths, bands, and the range left near a jammer
add_executable(tre_jamming_test tre_jamming_test.cpp ${PROJECT_SOURCE_DIR}/src/ACRE2Arma/signal/models/propagation_core.cpp ${PROJECT_SOURCE_DIR}/src/ACRE2Arma/signal/models/jamming.cpp)
target_include_directories(tre_jamming_test PRIVATE ${PROJECT_SOURCE_DIR}/src/ACRE2Arma/signal/models)
target_compile_features(tre_jamming_test PRIVATE cxx_std_17)
set_target_properties(tre_jamming_test PROPERTIES FOLDER Tests)

# Performance of the plugin's audio path with simulated talkers (not in run_tests.py: timing depends on the machine)
set(ACRE_NAME "tre_perf")
acre_set_linker_options()
add_executable(tre_perf tre_perf.cpp)
target_link_libraries(tre_perf ACRE2Core ACRE2Shared)
target_compile_features(tre_perf PRIVATE cxx_std_17)
set_target_properties(tre_perf PROPERTIES FOLDER Tests)

# Standalone ID-mapping contract test; no TeamSpeak SDK or audio device required.
add_executable(stonks_participant_registry_test stonks_participant_registry_test.cpp)
target_compile_features(stonks_participant_registry_test PRIVATE cxx_std_17)
set_target_properties(stonks_participant_registry_test PROPERTIES FOLDER Tests)

# Pure C++ wire framing checks, independent of TeamSpeak and Windows audio.
add_executable(stonks_control_frame_test stonks_control_frame_test.cpp)
target_compile_features(stonks_control_frame_test PRIVATE cxx_std_17)
set_target_properties(stonks_control_frame_test PROPERTIES FOLDER Tests)
