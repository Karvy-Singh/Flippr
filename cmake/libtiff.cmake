# Provides TIFF::TIFF from the system, or from a pinned download.
enable_language(C)
include(FetchContent)

if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

# A function keeps the libtiff build options out of the rest of the project.
function(flippr_add_libtiff)
  find_package(TIFF MODULE QUIET)
  if(TIFF_FOUND)
    message(STATUS "TIFF: using system libtiff ${TIFF_VERSION_STRING}")
    return()
  endif()

  message(STATUS "TIFF: no system libtiff, downloading 4.7.2 "
                 "(-DFLIPPR_TIFF=OFF skips it)")
  FetchContent_Declare(libtiff
    URL https://download.osgeo.org/libtiff/tiff-4.7.2.tar.gz
        https://ftp2.osuosl.org/pub/osgeo/download/libtiff/tiff-4.7.2.tar.gz
    URL_HASH SHA256=672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a)

  # Build only the static library, with the codecs that need nothing else.
  set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
  set(BUILD_SHARED_LIBS OFF)
  foreach(option
      tiff-tools tiff-tests tiff-contrib tiff-docs tiff-cxx
      zlib jpeg jbig lzma zstd webp)
    set(${option} OFF)
  endforeach()

  FetchContent_MakeAvailable(libtiff)
  add_library(TIFF::TIFF ALIAS tiff)
endfunction()

flippr_add_libtiff()
