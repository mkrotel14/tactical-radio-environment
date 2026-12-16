cmake_minimum_required(VERSION 3.10)

add_executable(stonks-rr-host main.cpp)
target_compile_features(stonks-rr-host PRIVATE cxx_std_17)
target_link_libraries(stonks-rr-host PRIVATE ACRE2Core ACRE2Shared xaudio2)
set_target_properties(stonks-rr-host PROPERTIES FOLDER ACRE2)
