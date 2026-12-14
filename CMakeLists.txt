cmake_minimum_required(VERSION 3.16)
project(flippr VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(flippr main.cpp history.cpp img/img.cpp)
target_include_directories(flippr PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

include(CTest)

if(BUILD_TESTING)
  add_executable(flippr_tests tests/image_test.cpp img/img.cpp)
  target_include_directories(flippr_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME image_conversion COMMAND flippr_tests)
endif()
