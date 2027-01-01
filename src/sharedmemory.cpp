/*
Copyright (c) 2012-2026, Kai Hugo Hustoft Endresen <kai.endresen@gmail.com>
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#include <sepia/sharedmemory.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <iostream>
#if defined( _WIN32 )
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif


namespace sepia {

namespace {
#if defined( _WIN32 )
// A file mapping backed by the page file, named in the session's namespace (Global\ would need a privilege).
// "name" and "/name" are the same stream, as on Linux.
std::string systemName( const std::string& a_name )
{
    return "Local\\sepia.stream." + ( !a_name.empty() && a_name[ 0 ] == '/' ? a_name.substr( 1 ) : a_name );
}

HANDLE native( SharedMemory::Handle a_handle )
{
    return reinterpret_cast<HANDLE>( a_handle );
}
#else
// POSIX shared memory names start with '/': FreeBSD and macOS need it, and Linux treats "name" and "/name" alike
// (/dev/shm/name). macOS also limits names to 31 characters.
std::string systemName( const std::string& a_name )
{
    return !a_name.empty() && a_name[ 0 ] == '/' ? a_name : "/" + a_name;
}

// Maps every page at once, where the system can: otherwise every 4 KB page faults when first touched, which made the
// first frames written to a new buffer about 9 times slower on Linux (and the first reads of them slower too).
#if defined( MAP_POPULATE )
constexpr int sm_prefault = MAP_POPULATE;
#elif defined( MAP_PREFAULT_READ )
constexpr int sm_prefault = MAP_PREFAULT_READ;
#else
constexpr int sm_prefault = 0;
#endif

int fd( SharedMemory::Handle a_handle )
{
    return static_cast<int>( a_handle );
}
#endif
}

bool SharedMemory::init( std::string& name, std::size_t bytes, Handle* handle )
{
#if defined( _WIN32 )
    const unsigned long long size = bytes;
    HANDLE mapping = CreateFileMappingA( INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, static_cast<DWORD>( size >> 32 ),
                                         static_cast<DWORD>( size & 0xffffffff ), systemName( name ).c_str() );
    if( mapping == NULL )
    {
        std::cerr << "ERROR: CreateFileMapping failed, error " << GetLastError() << std::endl;
        exit(1);
    }

    // An existing mapping is opened, keeping its own size.
    const bool created = GetLastError() != ERROR_ALREADY_EXISTS;
    *handle = reinterpret_cast<Handle>( mapping );
    return created;
#else
    bool retval;

    int file = shm_open( systemName( name ).c_str(), O_CREAT | O_RDWR | O_EXCL, 0777 );

    if( file >= 0 )
    {
        retval = true;

        if (ftruncate( file, bytes) == -1)
        {
            std::cerr << "Unable to allocate " << bytes << std::endl;
            shm_unlink( systemName( name ).c_str() );
            exit(1);
        }

    }
    else if( errno == EEXIST )
    {
        file = shm_open( systemName( name ).c_str(), O_RDWR, 0777 );
        retval = false;
    }
    else
    {
       std::cerr << "ERROR: " << strerror( errno ) << std::endl;
       exit(1);
    }

    *handle = file >= 0 ? file : sm_none;
    return retval;
#endif
}

bool SharedMemory::open( std::string& name, Handle* handle )
{
#if defined( _WIN32 )
    HANDLE mapping = OpenFileMappingA( FILE_MAP_ALL_ACCESS, FALSE, systemName( name ).c_str() );
    if( mapping == NULL )
    {
        return false;
    }

    *handle = reinterpret_cast<Handle>( mapping );
    return true;
#else
    const int file = shm_open( systemName( name ).c_str(), O_RDWR, 0777 );
    if( file >= 0 )
    {
        *handle = file;
        return true;
    }
    return false;
#endif
}

std::size_t SharedMemory::size( Handle handle )
{
#if defined( _WIN32 )
    // Windows has no call for the size of a mapping: map it and ask for the size of the view.
    void* view = MapViewOfFile( native( handle ), FILE_MAP_READ, 0, 0, 0 );
    if( view == NULL )
    {
        return 0;
    }

    MEMORY_BASIC_INFORMATION info{};
    const std::size_t size = VirtualQuery( view, &info, sizeof( info ) ) != 0 ? info.RegionSize : 0;
    UnmapViewOfFile( view );
    return size;
#else
    struct stat desc;
    if( fstat( fd( handle ), &desc ) != 0 || desc.st_size < 0 )
    {
        return 0;
    }

    return static_cast<std::size_t>( desc.st_size );
#endif
}

void SharedMemory::mapWrite( Handle handle, char **address )
{
#if defined( _WIN32 )
    *address = static_cast<char*>( MapViewOfFile( native( handle ), FILE_MAP_ALL_ACCESS, 0, 0, 0 ) );
    if( *address == NULL )
    {
        std::cerr << "MapViewOfFile failed : error " << GetLastError() << std::endl;
        exit(1);
    }
#else
    *address = (char*) mmap(0, size( handle ), PROT_READ | PROT_WRITE, MAP_SHARED | sm_prefault, fd( handle ), 0);
    if ( *address == (void *) -1) {
        std::cerr << "mmap failed : " << strerror(errno) << std::endl;
        exit(1);
    }
#endif
}

void SharedMemory::mapRead( Handle handle, char **address )
{
    // Copy on write: the reader's changes stay its own.
#if defined( _WIN32 )
    *address = static_cast<char*>( MapViewOfFile( native( handle ), FILE_MAP_COPY, 0, 0, 0 ) );
    if( *address == NULL )
    {
        std::cerr << "MapViewOfFile failed : error " << GetLastError() << std::endl;
        exit(1);
    }
#else
    *address = (char*) mmap(0, size( handle ), PROT_READ | PROT_WRITE, MAP_PRIVATE, fd( handle ), 0);
    if ( *address == (void *) -1) {
        std::cerr << "mmap failed : " << strerror(errno) << std::endl;
        exit(1);
    }
#endif
}

void SharedMemory::unmap( Handle handle, void* address )
{
#if defined( _WIN32 )
    (void)handle;
    UnmapViewOfFile( address );
#else
    munmap( address, size( handle ) );
#endif
}

void SharedMemory::closeHandle( Handle& handle )
{
    if( handle != sm_none )
    {
#if defined( _WIN32 )
        CloseHandle( native( handle ) );
#else
        ::close( fd( handle ) );
#endif
        handle = sm_none;
    }
}

void SharedMemory::close( std::string& name )
{
#if defined( _WIN32 )
    // The mapping goes away when the last process closes it: there is no name to remove.
    (void)name;
#else
    shm_unlink( systemName( name ).c_str() );
#endif
}

}
