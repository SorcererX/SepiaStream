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

#include <sepia/databuffer.h>
#include <sepia/sharedmemory.h>
#include <sepia/semaphore.h>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <unistd.h>
#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/stat.h>
#include <ctime>
#include <atomic>


namespace sepia
{
DataBuffer::DataBuffer( std::string a_name,
                        unsigned int count,
                        std::size_t elem_size ) : m_memoryPool( NULL )
                                           , m_name( a_name )
                                           , m_semaphore( NULL )
{
    const std::size_t bytes = sizeof( DataBuffer::header_t ) + count*( elem_size + sizeof( info_t ) );
    m_created = sepia::SharedMemory::init( m_name, bytes, &m_fd );

    sepia::SharedMemory::mapWrite( m_fd, &m_memoryPool );

    if( !m_created )
    {
        // A buffer of this name exists already, e.g. left by an earlier run. Reuse it only if it has the same
        // shape: frames would be written past the end of a smaller one. Otherwise replace it (and its semaphores).
        struct stat desc;
        fstat( m_fd, &desc );
        const header_t* existing = static_cast<const header_t*>( static_cast<void*>( m_memoryPool ) );
        if( static_cast<std::size_t>( desc.st_size ) != bytes || existing->elements != count || existing->elem_size != elem_size )
        {
            std::cout << "SHM: existing buffer has another size, recreating it" << std::endl;
            if( static_cast<std::size_t>( desc.st_size ) >= sizeof( header_t ) )
            {
                const int semid = semget( existing->sem_key, 0, 0 );
                if( semid >= 0 )
                {
                    semctl( semid, 0, IPC_RMID );
                }
            }

            sepia::SharedMemory::unmap( m_fd, m_memoryPool );
            sepia::SharedMemory::close( m_name );
            ::close( m_fd );
            m_created = sepia::SharedMemory::init( m_name, bytes, &m_fd );
            if( !m_created )
            {
                // Another writer may have created a different buffer before we reopened the name.
                ::close( m_fd );
                throw std::runtime_error( "Could not replace stream " + m_name );
            }
            sepia::SharedMemory::mapWrite( m_fd, &m_memoryPool );
        }
    }

    if( m_created )
    {
        std::cout << "SHM: Created" << std::endl;
        m_header = new (m_memoryPool) DataBuffer::header_t();

        // determine random key.
        std::string path = std::string( "/dev/shm/" ) + a_name;

        m_header->sem_key = ftok( path.c_str(), 'S' );

        // storing properties
        m_header->current_index = 0;
        m_header->published_count = 0;
        m_header->elements = count;
        m_header->elem_size = elem_size;

        elem_t element;
        for( unsigned int i = 0; i < m_header->elements; i++ )
        {
            get( i, element );
            element.info->complete = false;
            element.info->sequence = 0;
            element.info->index = i;
            element.info->size = m_header->elem_size;
            std::cout << "element.info->index: " << element.info->index << std::endl;
        }

    }
    else
    {
        void* addr = static_cast<void*>( m_memoryPool );
        m_header = static_cast<header_t*>( addr );
        std::cout << "header elements: " << m_header->elements << std::endl;
    }
    m_semaphore = new sepia::Semaphore( m_header->sem_key, m_header->elements );
    // Set last, so readers open the buffer only when the header and the semaphores are complete.
    std::atomic_ref<uint32_t>( m_header->ready ).store( sm_readyMagic, std::memory_order_release );
}

DataBuffer::DataBuffer( std::string a_name ) : DataBuffer( a_name, -1 )
{
}

DataBuffer::DataBuffer( std::string a_name, int a_timeoutMs ) : m_memoryPool( NULL )
                                                              , m_name( a_name )
                                                              , m_header( NULL )
                                                              , m_semaphore( NULL )
                                                              , m_fd( -1 )
                                                              , m_created( false )
{
    // Retried every 100 ms until the timeout: the buffer may not exist yet, or its creator may not have set it up
    // yet (the file exists before it has its size, header and semaphores).
    for( int waited = 0; ; waited += 100 )
    {
        if( sepia::SharedMemory::open( m_name, &m_fd ) )
        {
            struct stat desc;
            if( fstat( m_fd, &desc ) == 0 && static_cast<std::size_t>( desc.st_size ) >= sizeof( header_t ) )
            {
                sepia::SharedMemory::mapWrite( m_fd, &m_memoryPool );
                header_t* header = static_cast<header_t*>( static_cast<void*>( m_memoryPool ) );
                if( std::atomic_ref<uint32_t>( header->ready ).load( std::memory_order_acquire ) == sm_readyMagic )
                {
                    m_header = header;
                    break;
                }

                sepia::SharedMemory::unmap( m_fd, m_memoryPool );
                m_memoryPool = NULL;
            }

            ::close( m_fd );
            m_fd = -1;
        }

        if( a_timeoutMs >= 0 && waited >= a_timeoutMs )
        {
            return;
        }

        usleep( 100000 );
    }

    m_semaphore = new sepia::Semaphore( m_header->sem_key, m_header->elements );
}

DataBuffer::~DataBuffer()
{
    delete m_semaphore;
    if( m_memoryPool )
    {
        sepia::SharedMemory::unmap( m_fd, m_memoryPool );
    }

    if( m_fd >= 0 )
    {
        ::close( m_fd );
    }
}

bool DataBuffer::isOpen() const
{
    return m_header != NULL;
}

void DataBuffer::get( unsigned int index, elem_t& elem )
{
    if( index < m_header->elements )
    {
        void* addr = static_cast<void*>( m_memoryPool + sizeof( DataBuffer::header_t ) + index * ( m_header->elem_size + sizeof( info_t ) ) );
        elem.info = static_cast<info_t*>( addr );
        addr = static_cast<void*>( static_cast<char*>( addr ) + sizeof( info_t) );
        elem.data = static_cast<char*>( addr );
    }
    else
    {
        elem.info = NULL;
        elem.data = NULL;
    }
}


void DataBuffer::getReadAccess( elem_t& element )
{
    while( element.data == NULL )
    {

        unsigned int old_index = m_header->current_index;

        m_semaphore->wait( m_header->current_index );

        get( old_index, element );

        if( m_header->current_index == old_index )
        {
            //
            if( !element.info->complete )
            {
                std::cerr << "WARNING: The last writer released all semaphores but did not set complete flag." << std::endl;
                std::cerr << "         This is probably due to an application fault, waiting and retrying." << std::endl;
                releaseReadAccess( element );
                usleep( 1000000 );
            }
        }
    }
}

bool DataBuffer::getReadAccess( elem_t& element, int a_timeoutMs )
{
    if( !m_header )
    {
        return false;
    }

    // Wait on the element the writer fills now; it becomes readable when the writer publishes it.
    // A negative timeout waits forever, like getReadAccess( element ).
    timespec start;
    clock_gettime( CLOCK_MONOTONIC, &start );

    while( element.data == NULL )
    {
        int left = a_timeoutMs;
        if( a_timeoutMs >= 0 )
        {
            timespec now;
            clock_gettime( CLOCK_MONOTONIC, &now );
            left = a_timeoutMs - static_cast<int>( ( now.tv_sec - start.tv_sec ) * 1000 + ( now.tv_nsec - start.tv_nsec ) / 1000000 );
            if( left < 0 )
            {
                return false;
            }
        }

        unsigned int index = m_header->current_index;

        if( !m_semaphore->timedWait( index, left ) )
        {
            return false;
        }

        get( index, element );

        if( !element.info->complete )
        {
            // The writer released the element without publishing it (e.g. it closed): keep waiting.
            releaseReadAccess( element );
            usleep( 10000 );
        }
    }

    return true;
}

bool DataBuffer::getLatestReadAccess( elem_t& element, int a_timeoutMs )
{
    return getLatestReadAccess( element, a_timeoutMs, 0 );
}

bool DataBuffer::getLatestReadAccess( elem_t& element, int a_timeoutMs, uint64_t a_newerThan )
{
    if( !m_header )
    {
        return false;
    }

    timespec start;
    clock_gettime( CLOCK_MONOTONIC, &start );
    unsigned int published = m_header->last_published;

    if( published > 0 && published <= m_header->elements )
    {
        // The writer reuses an element only when no reader holds it, so it can only have started a new frame
        // in it if it went round the whole ring meanwhile; then the frame is not complete, and we wait instead.
        if( m_semaphore->timedWait( published - 1, 0 ) )
        {
            get( published - 1, element );
            if( element.info->complete && element.info->sequence > a_newerThan )
            {
                return true;
            }

            releaseReadAccess( element );
        }
    }

    // Wait for the frame being written: when published, it is newer than every frame published before.
    while( true )
    {
        int left = a_timeoutMs;
        if( a_timeoutMs >= 0 )
        {
            timespec now;
            clock_gettime( CLOCK_MONOTONIC, &now );
            left = a_timeoutMs - static_cast<int>( ( now.tv_sec - start.tv_sec ) * 1000 + ( now.tv_nsec - start.tv_nsec ) / 1000000 );
            if( left < 0 )
            {
                return false;
            }
        }

        if( !getReadAccess( element, left ) )
        {
            return false;
        }

        if( element.info->sequence > a_newerThan )
        {
            return true;
        }

        releaseReadAccess( element );
    }
}

void DataBuffer::getWriteAccess( elem_t& element )
{
    // locate free buffer.

    for( unsigned int index = m_header->current_index + 1; index < m_header->elements + m_header->current_index; index++ )
    {
        unsigned int real_idx = index % m_header->elements;

        // Checked and taken in one step, so a reader can not take it in between.
        if( m_semaphore->tryWaitAll( real_idx ) )
        {
            m_header->current_index = real_idx;
            get( real_idx, element );
            element.info->complete = false;
            return ;
        }
    }
    std::cout << "no free index found." << std::endl;

    // no free index found, picking next index and waiting (potentially).
    unsigned int index = ( m_header->current_index + 1 ) % m_header->elements;

    m_semaphore->waitAll( index );
    m_header->current_index = index;
    get( index, element );
    element.info->complete = false;

}

void DataBuffer::releaseWriteAccess( elem_t& element )
{
    if( element.info )
    {
        //std::cerr << "releaseWriteAccess() " << element.info->index << std::endl;
        m_semaphore->postAll( element.info->index );
    }
    element.data = NULL;
    element.info = NULL;
}

void DataBuffer::publish( elem_t& element )
{
    if( element.info )
    {
        element.info->sequence = ++m_header->published_count;
        element.info->complete = true;
        m_header->last_published = element.info->index + 1;
    }

    releaseWriteAccess( element );
}

void DataBuffer::releaseReadAccess( elem_t& element )
{
    if( element.info )
    {
        m_semaphore->post( element.info->index );
    }
    element.data = NULL;
    element.info = NULL;
}

void DataBuffer::remove()
{
    if( m_semaphore )
    {
        m_semaphore->remove();
    }

    sepia::SharedMemory::close( m_name );
}

unsigned int DataBuffer::getElementSize()
{
    if( m_header )
    {
        return m_header->elem_size;
    }
    else
    {
        return 0;
    }
}

unsigned int DataBuffer::getElementCount()
{
    if( m_header )
    {
        return m_header->elements;
    }
    else
    {
        return 0;
    }
}

}
