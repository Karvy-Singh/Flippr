cmake_minimum_required(VERSION 3.16...3.24)
project(flippr VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
foreach(tool ANIM_UTILS CWEBP DWEBP GIF2WEBP IMG2WEBP VWEBP WEBPINFO
             LIBWEBPMUX WEBPMUX EXTRAS)
  set(WEBP_BUILD_${tool} OFF)
endforeach()
FetchContent_Declare(libwebp
  URL https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz
  URL_HASH SHA256=e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564)
FetchContent_MakeAvailable(libwebp)

add_library(flippr_image STATIC img/img.cpp)
target_include_directories(flippr_image PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(flippr_image PRIVATE webp)

option(FLIPPR_ENABLE_TIFF "Enable single-page TIFF input and output" ON)
if(FLIPPR_ENABLE_TIFF)
  # libtiff uses older CMake policies. Honour the options below as a subproject.
  set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
  foreach(component tools tests contrib docs cxx)
    set(tiff-${component} OFF)
  endforeach()
  set(webp OFF) # TIFF's optional WebP codec is independent of Flippr's backend.
  FetchContent_Declare(libtiff
    URL https://download.osgeo.org/libtiff/tiff-4.7.2.tar.gz
    URL_HASH SHA256=672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a)
  FetchContent_MakeAvailable(libtiff)
  target_link_libraries(flippr_image PRIVATE TIFF::tiff)
  target_compile_definitions(flippr_image PUBLIC FLIPPR_HAS_TIFF)
endif()

add_executable(flippr main.cpp history.cpp)
target_link_libraries(flippr PRIVATE flippr_image)

include(CTest)

if(BUILD_TESTING)
  add_executable(flippr_tests tests/image_test.cpp)
  target_link_libraries(flippr_tests PRIVATE flippr_image webp)
  add_test(NAME image_conversion COMMAND flippr_tests plan-input.hdr plan-input.webp)
  set_tests_properties(image_conversion PROPERTIES FIXTURES_SETUP plan_inputs)

  add_test(NAME hdr_plan COMMAND flippr plan plan-input.hdr preview.png
           --exposure -0.5 --tone-map reinhard)
  set_tests_properties(hdr_plan PROPERTIES FIXTURES_REQUIRED plan_inputs
    PASS_REGULAR_EXPRESSION "Exposure: -0[.]5 EV[\r\n]+Tone mapping: reinhard")

  add_test(NAME webp_plan COMMAND flippr plan plan-input.webp preview.webp)
  set_tests_properties(webp_plan PROPERTIES FIXTURES_REQUIRED plan_inputs
    PASS_REGULAR_EXPRESSION "Encoding: lossy[\r\n]+Transparency: preserved or not present")

  add_test(NAME force_setup COMMAND ${CMAKE_COMMAND} -E copy plan-input.hdr
           force.png)
  set_tests_properties(force_setup PROPERTIES FIXTURES_REQUIRED plan_inputs
    FIXTURES_SETUP force_output)
  add_test(NAME force_replace COMMAND flippr convert plan-input.webp force.png
           --force)
  set_tests_properties(force_replace PROPERTIES
    FIXTURES_REQUIRED "plan_inputs;force_output" FIXTURES_SETUP force_result)
  add_test(NAME force_result COMMAND flippr inspect force.png)
  set_tests_properties(force_result PROPERTIES FIXTURES_REQUIRED force_result
    PASS_REGULAR_EXPRESSION "Dimensions: 3x1[\r\n]+Channels: 4")

  if(FLIPPR_ENABLE_TIFF)
    target_link_libraries(flippr_tests PRIVATE TIFF::tiff)
    add_test(NAME tiff_plan COMMAND flippr plan plan-input.webp preview.tiff)
    set_tests_properties(tiff_plan PROPERTIES FIXTURES_REQUIRED plan_inputs
      PASS_REGULAR_EXPRESSION "Encoding: lossless[\r\n]+Transparency: preserved or not present[\r\n]+TIFF: single page")
  else()
    add_test(NAME no_tiff COMMAND flippr --list-formats)
    set_tests_properties(no_tiff PROPERTIES FAIL_REGULAR_EXPRESSION "tif")
  endif()
endif()
