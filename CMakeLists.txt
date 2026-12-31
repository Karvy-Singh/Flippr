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
FetchContent_Declare(json
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa)
FetchContent_MakeAvailable(json)
FetchContent_Declare(picosha2
  URL https://codeload.github.com/okdshin/PicoSHA2/tar.gz/161cb3fc4170fa7a3eca9e582cebd27cc4d1fe29
  URL_HASH SHA256=6cf473a00c98298d3ddee0aed853e3c799791f49dbc01c996ea46cb248e85802)
FetchContent_MakeAvailable(picosha2)

add_library(flippr_image STATIC img/img.cpp img/formats.cpp
  img/file_info.cpp atomic_write.cpp)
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

add_library(flippr_history STATIC history.cpp folder_lock.cpp)
target_include_directories(flippr_history PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(flippr_history PUBLIC nlohmann_json::nlohmann_json
  PRIVATE flippr_image picosha2)
target_compile_definitions(flippr_history PUBLIC
  FLIPPR_VERSION="${PROJECT_VERSION}")

add_library(flippr_plan STATIC plan.cpp trial.cpp)
target_link_libraries(flippr_plan PUBLIC flippr_image)

add_executable(flippr main.cpp)
target_link_libraries(flippr PRIVATE flippr_plan flippr_history)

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
    PASS_REGULAR_EXPRESSION "Encoding: lossy, quality 90[\r\n]+Transparency: preserved or not present")

  add_executable(flippr_plan_tests tests/plan_test.cpp)
  target_link_libraries(flippr_plan_tests PRIVATE flippr_plan)
  add_test(NAME plan_promises COMMAND flippr_plan_tests)
  add_test(NAME plan_options COMMAND flippr plan plan-input.webp preview.webp
           --width 6 --filter bilinear --quality 40 --for web --trial)
  set_tests_properties(plan_options PROPERTIES FIXTURES_REQUIRED plan_inputs
    PASS_REGULAR_EXPRESSION "3x1 .3:1. -> 6x2.*lossy, quality 40.*For the web: .*Trial encodes.*[.]webp, quality 40: ")
  # plan_promises checks that no temporary folder is left behind.
  set_tests_properties(plan_promises plan_options PROPERTIES RESOURCE_LOCK trial)
  add_test(NAME plan_unknown_purpose COMMAND flippr plan plan-input.webp
           preview.png --for print)
  set_tests_properties(plan_unknown_purpose PROPERTIES
    PASS_REGULAR_EXPRESSION "^--for must be web, edit or archive")
  add_test(NAME plan_filter_alone COMMAND flippr plan plan-input.webp
           preview.png --filter bilinear)
  set_tests_properties(plan_filter_alone PROPERTIES
    PASS_REGULAR_EXPRESSION "^Specify --width or --height")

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

  add_executable(flippr_history_tests tests/history_test.cpp)
  find_package(Threads REQUIRED)
  target_link_libraries(flippr_history_tests PRIVATE flippr_history
    Threads::Threads)
  add_test(NAME history_journal COMMAND flippr_history_tests)
  add_test(NAME undo_cli COMMAND ${CMAKE_COMMAND}
    -DFLIPPR=$<TARGET_FILE:flippr> -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/undo_test.cmake)
  set_tests_properties(undo_cli PROPERTIES FIXTURES_REQUIRED plan_inputs)

  add_test(NAME history_convert COMMAND flippr convert plan-input.hdr
           history.webp --quality 40 --exposure -1 --force)
  set_tests_properties(history_convert PROPERTIES FIXTURES_REQUIRED plan_inputs
    FIXTURES_SETUP history_first)
  add_test(NAME history_resize COMMAND flippr resize plan-input.webp
           history.webp --width 6 --force)
  set_tests_properties(history_resize PROPERTIES
    FIXTURES_REQUIRED "plan_inputs;history_first" FIXTURES_SETUP history_result)
  add_test(NAME history_output COMMAND flippr history history.webp)
  set_tests_properties(history_output PROPERTIES FIXTURES_REQUIRED history_result
    PASS_REGULAR_EXPRESSION "^Latest: resize[^:]*Time: [^P]*Settings: width 6, height 2, quality 90[^P]*Previous: convert[^P]*Settings: quality 40, exposure -1.0, tone_map clamp")

  add_test(NAME resize_bilinear COMMAND flippr resize plan-input.webp
           filtered.png --width 6 --filter bilinear --force)
  set_tests_properties(resize_bilinear PROPERTIES
    FIXTURES_REQUIRED plan_inputs FIXTURES_SETUP filtered)
  add_test(NAME resize_unknown_filter COMMAND flippr resize plan-input.webp
           filtered.png --width 9 --filter cubic --force)
  set_tests_properties(resize_unknown_filter PROPERTIES
    FIXTURES_REQUIRED "plan_inputs;filtered" FIXTURES_SETUP filter_rejected
    PASS_REGULAR_EXPRESSION "^Filter must be nearest or bilinear")
  # The rejected command must not have replaced the first result.
  add_test(NAME resize_filter_history COMMAND flippr history filtered.png)
  set_tests_properties(resize_filter_history PROPERTIES
    FIXTURES_REQUIRED "filtered;filter_rejected"
    PASS_REGULAR_EXPRESSION "^Latest: resize[^:]*Time: [^P]*Settings: width 6, height 2, filter bilinear")

  # A history that can't be written must not fail the conversion.
  add_test(NAME history_block COMMAND ${CMAKE_COMMAND} -E make_directory
           blocked.webp.flippr-history)
  set_tests_properties(history_block PROPERTIES FIXTURES_SETUP history_blocked)
  add_test(NAME history_failure COMMAND flippr convert plan-input.webp
           blocked.webp --force)
  set_tests_properties(history_failure PROPERTIES
    FIXTURES_REQUIRED "plan_inputs;history_blocked")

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
