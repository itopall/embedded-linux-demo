cmake_minimum_required(VERSION 3.16)
project(thermguardd VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion)

option(THERMGUARDD_DAEMON "Build the daemon (needs libmosquitto)" ON)
option(THERMGUARDD_TESTS "Build the unit tests" OFF)

add_library(hwmon STATIC src/hwmon.cpp)
target_include_directories(hwmon PUBLIC src)

if(THERMGUARDD_DAEMON)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(MOSQUITTO REQUIRED IMPORTED_TARGET libmosquitto)
  add_executable(thermguardd src/main.cpp src/publisher.cpp)
  target_link_libraries(thermguardd PRIVATE hwmon PkgConfig::MOSQUITTO)
  install(TARGETS thermguardd RUNTIME DESTINATION sbin)
endif()

if(THERMGUARDD_TESTS)
  enable_testing()
  add_executable(hwmon_test tests/hwmon_test.cpp)
  target_link_libraries(hwmon_test PRIVATE hwmon)
  add_test(NAME hwmon COMMAND hwmon_test)
endif()
