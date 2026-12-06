cmake_minimum_required(VERSION 3.25)
project(MapArchiveNative LANGUAGES C CXX)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(STORM_USE_BUNDLED_LIBRARIES ON CACHE BOOL "" FORCE)
set(STORM_SKIP_INSTALL ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(STORM_UNICODE ON CACHE BOOL "" FORCE)

# All 63 WC3 editing, compaction, bounds-checking, and zlib-level-8 adaptations are
# landed directly in plugin/StormLib/src/*.cpp (with StormEditingAdapter.inc included
# via relative path from SFileAddFile.cpp).
add_subdirectory(../StormLib stormlib)
target_include_directories(storm PRIVATE ../StormLib/src ${CMAKE_CURRENT_SOURCE_DIR})
set_property(SOURCE ../StormLib/src/SFileAddFile.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/StormEditingAdapter.inc")

add_library(MapArchiveNative SHARED MapArchiveNative.cpp MapArchiveNative.def)
target_include_directories(MapArchiveNative PRIVATE ../StormLib/src)
target_link_libraries(MapArchiveNative PRIVATE storm)
target_compile_definitions(MapArchiveNative PRIVATE UNICODE _UNICODE)
target_compile_features(MapArchiveNative PRIVATE cxx_std_17)
target_compile_options(MapArchiveNative PRIVATE /utf-8 /W4)
target_link_options(MapArchiveNative PRIVATE /DYNAMICBASE /NXCOMPAT)

if(MSVC)
    get_filename_component(_map_archive_trim_root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    file(TO_NATIVE_PATH "${_map_archive_trim_root}" _map_archive_trim_root_native)
    target_compile_options(storm PRIVATE "/d1trimfile:${_map_archive_trim_root_native}")
    target_compile_options(MapArchiveNative PRIVATE "/d1trimfile:${_map_archive_trim_root_native}")
endif()
