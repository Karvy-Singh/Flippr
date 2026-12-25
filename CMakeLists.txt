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
endif()
