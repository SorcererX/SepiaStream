# Cross-compiling for 64-bit Windows with MinGW-w64, as SepiaComm's Conan profile does (GCC 16 or newer, win32 thread
# model). The compiler is x86_64-w64-mingw32-gcc in PATH, or in $MINGW_ROOT/bin when MINGW_ROOT is set:
#   cmake -S . -B build-windows -DCMAKE_TOOLCHAIN_FILE=toolchains/mingw-w64-x86_64.cmake
# zlib must be in the toolchain's own folder then (e.g. Ubuntu's libz-mingw-w64-dev); otherwise use conanfile.txt.
set( CMAKE_SYSTEM_NAME Windows )
set( CMAKE_SYSTEM_PROCESSOR x86_64 )
if( DEFINED ENV{MINGW_ROOT} AND NOT "$ENV{MINGW_ROOT}" STREQUAL "" )
    set( MINGW_BIN "$ENV{MINGW_ROOT}/bin/" )
    set( CMAKE_FIND_ROOT_PATH "$ENV{MINGW_ROOT}/x86_64-w64-mingw32" )
else()
    set( MINGW_BIN "" )
    set( CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32 )
endif()
set( CMAKE_C_COMPILER ${MINGW_BIN}x86_64-w64-mingw32-gcc )
set( CMAKE_CXX_COMPILER ${MINGW_BIN}x86_64-w64-mingw32-g++ )
set( CMAKE_RC_COMPILER ${MINGW_BIN}x86_64-w64-mingw32-windres )
set( CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER )
set( CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY )
set( CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY )
