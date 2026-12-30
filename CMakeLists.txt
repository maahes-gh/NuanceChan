cmake_minimum_required(VERSION 3.22)
project(NuanceChan VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/utf-8 /permissive- /W4 /EHsc)
endif()
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Widgets Concurrent)

# The matching knows nothing of Qt and can be tested without a window.
add_library(core STATIC
  src/core/align.cpp src/core/midi.cpp src/core/nuance.cpp src/core/repeats.cpp
  src/core/score.cpp src/core/tempo.cpp src/core/touch.cpp src/core/xml.cpp)
target_include_directories(core PUBLIC src)

add_library(window STATIC
  src/window.cpp src/chart.cpp src/widgets.cpp src/motion.cpp src/theme.cpp src/io.cpp)
target_link_libraries(window PUBLIC core Qt6::Widgets Qt6::Concurrent PRIVATE Qt6::CorePrivate)

add_executable(NuanceChan WIN32 src/main.cpp src/app.rc)
target_compile_definitions(NuanceChan PRIVATE VERSION="${PROJECT_VERSION}")
target_link_libraries(NuanceChan PRIVATE window)
qt_add_resources(NuanceChan "art" PREFIX "/" FILES src/app.ico)

add_library(piece STATIC tests/piece.cpp)
target_link_libraries(piece PUBLIC core)
add_executable(core-test tests/check.cpp)
target_link_libraries(core-test PRIVATE piece)
add_executable(window-test tests/window.cpp)
target_link_libraries(window-test PRIVATE piece window Qt6::CorePrivate)
enable_testing()
add_test(NAME core COMMAND core-test)
foreach(part names whole-way settings problems next-song changes)
  add_test(NAME window-${part} COMMAND window-test ${part})
  set_tests_properties(window-${part} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
endforeach()

install(TARGETS NuanceChan RUNTIME DESTINATION .)
