# Headless probe: loads the Plumb QML plugin and prints what the matrix would show.
cmake_minimum_required(VERSION 3.20)
project(plumbprobe LANGUAGES CXX)
find_package(Qt6 REQUIRED COMPONENTS Gui Qml)
add_executable(plumbprobe main.cpp)
target_link_libraries(plumbprobe Qt6::Gui Qt6::Qml)
