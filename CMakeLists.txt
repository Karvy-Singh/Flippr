cmake_minimum_required(VERSION 3.16)
project(flippr VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(FLIPPR_TIFF "Read and write TIFF with libtiff" ON)

add_library(flippr_image STATIC img/img.cpp)
target_include_directories(flippr_image PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(FLIPPR_TIFF)
  include(cmake/libtiff.cmake)
  target_sources(flippr_image PRIVATE img/tiff_io.cpp)
  target_compile_definitions(flippr_image PUBLIC FLIPPR_HAS_TIFF)
  target_link_libraries(flippr_image PUBLIC TIFF::TIFF)
endif()

add_executable(flippr main.cpp history.cpp)
target_link_libraries(flippr PRIVATE flippr_image)

include(CTest)

if(BUILD_TESTING)
  add_executable(flippr_tests tests/image_test.cpp)
  target_link_libraries(flippr_tests PRIVATE flippr_image)
  add_test(NAME image_conversion COMMAND flippr_tests plan-input.hdr)
  set_tests_properties(image_conversion PROPERTIES FIXTURES_SETUP hdr_input)

  add_test(NAME hdr_plan COMMAND flippr plan plan-input.hdr preview.png
           --exposure -0.5 --tone-map reinhard)
  set_tests_properties(hdr_plan PROPERTIES FIXTURES_REQUIRED hdr_input
    PASS_REGULAR_EXPRESSION "Exposure: -0[.]5 EV[\r\n]+Tone mapping: reinhard")

  add_test(NAME list_formats COMMAND flippr --list-formats)
  if(FLIPPR_TIFF)
    set_tests_properties(list_formats PROPERTIES
      PASS_REGULAR_EXPRESSION "Input: .* tif tiff[\r\n]+Output: .* tif tiff")

    add_executable(tiff_tests tests/tiff_test.cpp)
    target_link_libraries(tiff_tests PRIVATE flippr_image)
    add_test(NAME tiff_conversion COMMAND tiff_tests)
  else()
    set_tests_properties(list_formats PROPERTIES FAIL_REGULAR_EXPRESSION "tif")
  endif()
endif()
