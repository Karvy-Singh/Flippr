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
  add_test(NAME image_conversion COMMAND flippr_tests plan-input.hdr)
  set_tests_properties(image_conversion PROPERTIES FIXTURES_SETUP hdr_input)

  add_test(NAME hdr_plan COMMAND flippr plan plan-input.hdr preview.png
           --exposure -0.5 --tone-map reinhard)
  set_tests_properties(hdr_plan PROPERTIES FIXTURES_REQUIRED hdr_input
    PASS_REGULAR_EXPRESSION "Exposure: -0[.]5 EV[\r\n]+Tone mapping: reinhard")
endif()
