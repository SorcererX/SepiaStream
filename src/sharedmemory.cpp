/*
Copyright (c) 2012-2015, Kai Hugo Hustoft Endresen <kai.endresen@gmail.com>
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
#include <fcntl.h>
#include <iostream>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>


namespace sepia {

namespace {
// POSIX shared memory names start with '/': FreeBSD and macOS need it, and Linux treats "name" and "/name" alike
// (/dev/shm/name). macOS also limits names to 31 characters.
std::string shmName( const std::string& a_name )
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
}

bool SharedMemory::init( std::string& name, std::size_t bytes, int* fd )
{
    bool retval;

    *fd = shm_open( shmName( name ).c_str(), O_CREAT | O_RDWR | O_EXCL, 0777 );

    if( *fd >= 0 )
    {
        retval = true;

        if (ftruncate( *fd, bytes) == -1)
        {
            std::cerr << "Unable to allocate " << bytes << std::endl;
            shm_unlink( shmName( name ).c_str() );
            exit(1);
        }

    }
    else if( errno == EEXIST )
    {
        *fd = shm_open( shmName( name ).c_str(), O_RDWR, 0777 );
        retval = false;
    }
    else
    {
       std::cerr << "ERROR: " << strerror( errno ) << std::endl;
       exit(1);
    }

    return retval;
}

bool SharedMemory::open( std::string& name, int* fd )
{
    *fd = shm_open( shmName( name ).c_str(), O_RDWR, 0777 );
    if( *fd >= 0 )
    {
        return true;
    }
    return false;
}


void SharedMemory::mapWrite( int fd, char **address )
{
    /* Map memory object */

    struct stat desc;

    fstat( fd, &desc );

    *address = (char*) mmap(0, desc.st_size, PROT_READ | PROT_WRITE, MAP_SHARED | sm_prefault, fd, 0);
    if ( *address == (void *) -1) {
        std::cerr << "mmap failed : " << strerror(errno) << std::endl;
        exit(1);
    }
}

void SharedMemory::mapRead( int fd, char **address )
{
    /* Map memory object */

    struct stat desc;

    fstat( fd, &desc );


    *address = (char*) mmap(0, desc.st_size, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    if ( *address == (void *) -1) {
        std::cerr << "mmap failed : " << strerror(errno) << std::endl;
        exit(1);
    }
}

void SharedMemory::unmap( int fd, void* address )
{
    struct stat desc;

    fstat( fd, &desc );

    munmap( address, desc.st_size );
}

void SharedMemory::close( std::string& name )
{
    shm_unlink( shmName( name ).c_str() );
}


}
