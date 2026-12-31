cmake_minimum_required(VERSION 3.16)

set(rgba "${CMAKE_CURRENT_BINARY_DIR}/plan-input.webp")
set(hdr "${CMAKE_CURRENT_BINARY_DIR}/plan-input.hdr")
set(gray "${CMAKE_CURRENT_BINARY_DIR}/plan-gray.png")
set(opaque "${CMAKE_CURRENT_BINARY_DIR}/plan-opaque.png")
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef test_id)
set(test_dir "${CMAKE_CURRENT_BINARY_DIR}/plan-test-${test_id}")
file(MAKE_DIRECTORY "${test_dir}")

function(run result)
  execute_process(COMMAND "${FLIPPR}" ${ARGN}
    WORKING_DIRECTORY "${test_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(NOT status STREQUAL "0")
    string(REPLACE ";" " " command "${ARGN}")
    message(FATAL_ERROR "${command} in ${test_dir}: got ${status}\n${output}${error}")
  endif()
  set(${result} "${output}" PARENT_SCOPE)
endfunction()

run(formats --list-formats)
string(REGEX REPLACE "^.*Output: |\n" "" outputs "${formats}")
string(REPLACE " " ";" outputs "${outputs}")

# Compares everything after the metadata line, so extra advice fails too.
function(expect_advice expected input output)
  run(report plan "${input}" "${output}" ${ARGN})
  string(REGEX REPLACE "^.*\nMetadata[^\n]*\n" "" advice "${report}")
  if(NOT advice STREQUAL expected)
    message(FATAL_ERROR "${input} -> ${output}: expected\n${expected}\ngot\n${advice}")
  endif()
  set(transparency "preserved or not present")
  if(expected MATCHES "drops the transparency")
    set(transparency "will be lost")
  endif()
  if(NOT report MATCHES "\nTransparency: ${transparency}\n")
    message(FATAL_ERROR "${input} -> ${output}: wrong transparency in\n${report}")
  endif()

  # A suggestion has to be a real output that keeps what would be lost, so a
  # copy in that format gets the warning again.
  string(REGEX MATCHALL "Alternative: [.][a-z]+" suggestions "${advice}")
  foreach(suggestion IN LISTS suggestions)
    string(REPLACE "Alternative: ." "" format "${suggestion}")
    if(NOT format IN_LIST outputs)
      message(FATAL_ERROR ".${format} is not one of the outputs: ${outputs}")
    endif()
    run(copied convert "${input}" "copy.${format}" --force)
    run(report plan "copy.${format}" "${output}")
    if(NOT report MATCHES "\nWarning: ")
      message(FATAL_ERROR "${input} lost something as .${format}:\n${report}")
    endif()
  endforeach()
endfunction()

set(png "Alternative: .png keeps it (lossless)\n")
set(webp "Alternative: .webp keeps it (lossy)\n")
set(tif "")
if("tif" IN_LIST outputs)
  set(tif "Alternative: .tif keeps it (lossless, uncompressed)\n")
endif()

# JPEG and HDR never store transparency, and BMP only does for colour images.
expect_advice("Warning: .jpg output drops the transparency\n${png}${webp}${tif}"
  "${rgba}" preview.jpg)
expect_advice("Warning: .jpeg output drops the transparency\n${png}${webp}"
  "${gray}" preview.jpeg)
expect_advice("Warning: .hdr output drops the transparency\n${png}${tif}"
  "${rgba}" preview.hdr)
expect_advice("Warning: .bmp output drops the transparency\n${png}"
  "${gray}" preview.bmp)

# WebP can't store more than 16383 pixels per side.
run(resized resize "${rgba}" wide.png --width 16384 --height 1)
expect_advice("Warning: .jpg output drops the transparency\n${png}${tif}"
  wide.png preview.jpg)

# Nothing to suggest if nothing is lost, or only to the lossy encoding.
foreach(format IN LISTS outputs)
  if(NOT format MATCHES "^(jpe?g|hdr)$")
    expect_advice("" "${rgba}" preview.${format})
  endif()
  expect_advice("" "${opaque}" preview.${format})
endforeach()
expect_advice("" "${hdr}" preview.hdr)

set(range "Warning: .png output reduces the HDR range to 8 bits per channel\n")
string(APPEND range
  "Alternative: .hdr keeps the full range, but fewer programs can open it\n")
set(tone_map "Alternative: --tone-map reinhard compresses highlights instead of clipping them\n")
expect_advice("${range}${tone_map}" "${hdr}" preview.png)
expect_advice("${range}" "${hdr}" preview.png --tone-map reinhard)

file(REMOVE_RECURSE "${test_dir}")
