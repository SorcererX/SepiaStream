cmake_minimum_required( VERSION 3.16.3 )
# The element locks wait with os_sync_wait_on_address, which macOS has from 14.4 (set before project()).
set( CMAKE_OSX_DEPLOYMENT_TARGET "14.4" CACHE STRING "Oldest macOS version to run on (14.4 or newer)" )
project(SepiaStream C CXX ASM)
include( ExternalProject )

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if( WIN32 )
    # All Windows code is position independent; -fPIC only makes MinGW warn.
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -O2 -pthread")
    if( MINGW )
        # The MinGW runtime (libstdc++, libgcc, winpthread) linked in, so the programs run without its DLLs.
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static")
    endif()
else()
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC -O2 -pthread")
endif()
set(CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR})

set(BUILD_EXAMPLES ON CACHE BOOL "Build examples")
set(BUILD_DAEMONS ON CACHE BOOL "Build daemons")
set(BUILD_TESTING OFF CACHE BOOL "Build tests")

set( NETWORK_INCLUDES
    ${CMAKE_SOURCE_DIR}/defs/sepia/network/tcpsocket.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/network/client.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/network/server.h )
set( SEPIA_INCLUDES
    ${CMAKE_SOURCE_DIR}/defs/sepia/reader.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/writer.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/stream.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/databuffer.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/sharedmemory.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/pixelformat.h )
set( UTIL_INCLUDES
    ${CMAKE_SOURCE_DIR}/defs/sepia/util/threadobject.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/util/helper.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/util/progargs.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/util/threadbarrier.h )
set( COMPRESSION_INCLUDES
    ${CMAKE_SOURCE_DIR}/defs/sepia/compression/common.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/compression/decompress.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/compression/compress.h
    ${CMAKE_SOURCE_DIR}/defs/sepia/compression/enc3b11b.h )

set( HEADER_FILES ${NETWORK_INCLUDES} ${SEPIA_INCLUDES} ${UTIL_INCLUDES} ${COMPRESSION_INCLUDES} )
set( SEPIA_SOURCES
    ${CMAKE_SOURCE_DIR}/src/reader.cpp
    ${CMAKE_SOURCE_DIR}/src/writer.cpp
    ${CMAKE_SOURCE_DIR}/src/stream.cpp
    ${CMAKE_SOURCE_DIR}/src/databuffer.cpp
    ${CMAKE_SOURCE_DIR}/src/elementlock.h
    ${CMAKE_SOURCE_DIR}/src/elementlock.cpp
    ${CMAKE_SOURCE_DIR}/src/sharedmemory.cpp )
set( NETWORK_SOURCES
    ${CMAKE_SOURCE_DIR}/src/network/tcpsocket.cpp
    ${CMAKE_SOURCE_DIR}/src/network/client.cpp
    ${CMAKE_SOURCE_DIR}/src/network/server.cpp )
set( UTIL_SOURCES
    ${CMAKE_SOURCE_DIR}/src/util/threadobject.cpp
    ${CMAKE_SOURCE_DIR}/src/util/helper.cpp
    ${CMAKE_SOURCE_DIR}/src/util/progargs.cpp )
set( COMPRESSION_SOURCES
    ${CMAKE_SOURCE_DIR}/src/compression/common.cpp
    ${CMAKE_SOURCE_DIR}/src/compression/decompress.cpp
    ${CMAKE_SOURCE_DIR}/src/compression/compress.cpp
    ${CMAKE_SOURCE_DIR}/src/compression/enc3b11b.cpp )

set( SOURCE_FILES ${SEPIA_SOURCES} ${NETWORK_SOURCES} ${UTIL_SOURCES} ${COMPRESSION_SOURCES} )
include_directories(defs)

add_library( ${PROJECT_NAME} ${SOURCE_FILES} ${HEADER_FILES} )
# Sepia::Stream, here and for programs that find the installed SepiaStream with find_package( SepiaStream ).
add_library( Sepia::Stream ALIAS ${PROJECT_NAME} )
set_target_properties( ${PROJECT_NAME} PROPERTIES EXPORT_NAME Stream )
target_include_directories( ${PROJECT_NAME} PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/defs> $<INSTALL_INTERFACE:include> )

# The compression code uses zlib (a public header includes zlib.h).
find_package( ZLIB REQUIRED )
find_package( Threads REQUIRED )
target_link_libraries( ${PROJECT_NAME} PUBLIC ZLIB::ZLIB Threads::Threads )

# shm_open is in librt on Linux and FreeBSD; macOS has it in libSystem. Windows needs Winsock.
if( WIN32 )
    target_link_libraries( ${PROJECT_NAME} PUBLIC ws2_32 )
elseif( NOT APPLE )
    target_link_libraries( ${PROJECT_NAME} PUBLIC rt )
endif()

add_subdirectory(examples)
add_subdirectory(daemons)

if(BUILD_TESTING)
    enable_testing()
    add_executable( single_writer tests/single_writer.cpp )
    target_link_libraries( single_writer PRIVATE Sepia::Stream )
    add_test( NAME single_writer COMMAND single_writer )
    set_tests_properties( single_writer PROPERTIES TIMEOUT 20 )
endif()

install( TARGETS ${PROJECT_NAME} EXPORT SepiaStreamTargets ARCHIVE DESTINATION lib LIBRARY DESTINATION lib RUNTIME DESTINATION bin )
# CMake package files: find_package( SepiaStream ) gives Sepia::Stream.
install( EXPORT SepiaStreamTargets NAMESPACE Sepia:: DESTINATION lib/cmake/SepiaStream )
include( CMakePackageConfigHelpers )
configure_package_config_file( cmake/SepiaStreamConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/SepiaStreamConfig.cmake
    INSTALL_DESTINATION lib/cmake/SepiaStream )
install( FILES ${CMAKE_CURRENT_BINARY_DIR}/SepiaStreamConfig.cmake DESTINATION lib/cmake/SepiaStream )
install( FILES ${SEPIA_INCLUDES}   DESTINATION include/sepia )
install( FILES ${NETWORK_INCLUDES} DESTINATION include/sepia/network )
install( FILES ${UTIL_INCLUDES} DESTINATION include/sepia/util )
install( FILES ${COMPRESSION_INCLUDES} DESTINATION include/sepia/compression )
