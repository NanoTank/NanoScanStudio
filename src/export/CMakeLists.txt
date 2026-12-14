# SPDX-License-Identifier: GPL-3.0-or-later
include(CheckCXXSymbolExists)
include(CMakePushCheckState)
cmake_push_check_state(RESET)
set(CMAKE_REQUIRED_LIBRARIES JPEG::JPEG)
check_cxx_symbol_exists(jpeg_write_icc_profile "cstddef;cstdio;jpeglib.h" JPEG_HAS_ICC_WRITER)
cmake_pop_check_state()
if(NOT JPEG_HAS_ICC_WRITER)
    message(FATAL_ERROR "Image export requires libjpeg with jpeg_write_icc_profile (such as libjpeg-turbo).")
endif()

add_library(nanoscan_image_export STATIC imageexport.cpp imageexport.h exportio.h pdfexport.cpp pdfexport.h)
target_include_directories(nanoscan_image_export PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nanoscan_image_export PUBLIC nanoscan_active_job_store PRIVATE PNG::PNG TIFF::TIFF JPEG::JPEG ZLIB::ZLIB)
