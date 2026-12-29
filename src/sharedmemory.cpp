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
#include <cstdio>
#include <sys/errno.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/fcntl.h>
#include <sys/file.h>
#include <system_error>
#include <iostream>
#include <unistd.h>
#include <cstring>


namespace sepia {

bool SharedMemory::init( std::string& name, std::size_t bytes, int* fd )
{
    struct stat desc;
    do
    {
        *fd = shm_open( name.c_str(), O_CREAT | O_RDWR, 0777 );
        if( *fd < 0 )
        {
            throw std::system_error( errno, std::generic_category(), "Opening stream " + name );
        }

        // Lock before sizing, mapping or replacing the buffer. Readers use open() without taking the lock.
        if( flock( *fd, LOCK_EX | LOCK_NB ) == -1 || fstat( *fd, &desc ) == -1 )
        {
            const int error = errno;
            ::close( *fd );
            throw std::system_error( error, std::generic_category(), "Acquiring writer for " + name );
        }

        // The previous writer may have unlinked this object between shm_open() and flock().
        if( desc.st_nlink == 0 )
        {
            ::close( *fd );
        }
    }
    while( desc.st_nlink == 0 );

    if( desc.st_size != 0 )
    {
        return false;
    }

    // The first writer to hold the lock initializes the object, even if another process opened it first.
    if( ftruncate( *fd, bytes ) == -1 )
    {
        const int error = errno;
        shm_unlink( name.c_str() );
        ::close( *fd );
        throw std::system_error( error, std::generic_category(), "Sizing stream " + name );
    }
    return true;
}

bool SharedMemory::open( std::string& name, int* fd )
{
    //*fd = shm_open( name.c_str(), O_RDONLY, 0777 );
    *fd = shm_open( name.c_str(), O_RDWR, 0777 );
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

    // MAP_POPULATE maps all pages now: otherwise every 4 KB page faults when first touched, which made the first
    // frames written to a new buffer about 9 times slower (and the first reads of them slower too).
    *address = (char*) mmap(0, desc.st_size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, fd, 0);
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
    shm_unlink( name.c_str() );
}


}
