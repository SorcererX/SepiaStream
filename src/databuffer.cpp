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
#include "elementlock.h"
#include <cstring>
#include <iostream>
#include <new>
#include <stdexcept>
#include <atomic>
#include <chrono>
#include <thread>


using namespace std::chrono_literals;

namespace sepia
{

std::size_t DataBuffer::locksOffset()
{
    return ( sizeof( header_t ) + alignof( ElementLock ) - 1 ) / alignof( ElementLock ) * alignof( ElementLock );
}

std::size_t DataBuffer::layoutSize( unsigned int a_count, std::size_t a_elemSize )
{
    return locksOffset() + a_count * ( sizeof( ElementLock ) + a_elemSize + sizeof( info_t ) );
}

DataBuffer::DataBuffer( std::string a_name,
                        unsigned int count,
                        std::size_t elem_size ) : m_memoryPool( NULL )
                                           , m_name( a_name )
                                           , m_header( NULL )
                                           , m_locks( NULL )
                                           , m_writer( true )
{
    const std::size_t bytes = layoutSize( count, elem_size );
    const uint32_t me = process::id();
    m_created = sepia::SharedMemory::init( m_name, bytes, &m_fd );

    if( !m_created )
    {
        // A buffer of this name exists already: left by an earlier run, being created by another writer that just
        // started, or in use by a running writer. Wait (up to 2 s) until its creator has set it up.
        header_t* existing = NULL;
        std::size_t existingSize = 0;
        for( int waited = 0; waited <= 2000; waited += 100 )
        {
            existingSize = sepia::SharedMemory::size( m_fd );
            if( existingSize >= sizeof( header_t ) )
            {
                sepia::SharedMemory::mapWrite( m_fd, &m_memoryPool );
                existing = static_cast<header_t*>( static_cast<void*>( m_memoryPool ) );
                if( std::atomic_ref<uint32_t>( existing->ready ).load( std::memory_order_acquire ) == sm_readyMagic )
                {
                    break;
                }

                sepia::SharedMemory::unmap( m_fd, m_memoryPool );
                m_memoryPool = NULL;
                existing = NULL;
            }

            std::this_thread::sleep_for( 100ms );
        }

        // Claimed in one step, so of two writers starting at once only one gets it.
        uint32_t owner = existing ? std::atomic_ref<uint32_t>( existing->owner ).load() : 0;
        if( existing && owner != 0 && process::alive( owner ) )
        {
            refuse( owner );
        }

        if( existing && existingSize >= bytes && existing->elements == count && existing->elem_size == elem_size )
        {
            // The same shape: take it over, so readers that have it open go on reading.
            if( !std::atomic_ref<uint32_t>( existing->owner ).compare_exchange_strong( owner, me ) )
            {
                refuse( owner );
            }
        }
        else
        {
            // Another shape or layout (frames would be written past the end of a smaller one), or never set up:
            // replace it.
            std::cout << "SHM: existing buffer has another size or layout, recreating it" << std::endl;
            if( existing && existingSize >= layoutSize( existing->elements, existing->elem_size ) )
            {
                // As remove(): readers that have the old one open stop waiting for frames in it, and can open the new one.
                std::atomic_ref<uint32_t>( existing->removed ).store( 1 );
                ElementLock* locks = static_cast<ElementLock*>( static_cast<void*>( m_memoryPool + locksOffset() ) );
                for( unsigned int i = 0; i < existing->elements; i++ )
                {
                    locks[ i ].attach();
                    locks[ i ].wakeAll();
                    locks[ i ].detach();
                }
            }
            if( m_memoryPool )
            {
                sepia::SharedMemory::unmap( m_fd, m_memoryPool );
                m_memoryPool = NULL;
            }
            sepia::SharedMemory::closeHandle( m_fd );
            sepia::SharedMemory::close( m_name );
            m_created = sepia::SharedMemory::init( m_name, bytes, &m_fd );
#if defined( _WIN32 )
            // A mapping lives as long as a process has it open: give its readers time to see it removed and let go.
            for( int waited = 0; !m_created && waited < 2000; waited += 100 )
            {
                sepia::SharedMemory::closeHandle( m_fd );
                std::this_thread::sleep_for( 100ms );
                m_created = sepia::SharedMemory::init( m_name, bytes, &m_fd );
            }
#endif
            if( !m_created )
            {
                sepia::SharedMemory::closeHandle( m_fd );
                throw std::runtime_error( "SepiaStream: could not recreate stream " + m_name + ": another writer created it meanwhile, or (on Windows) readers still have the old one open" );
            }
        }
    }

    if( m_created )
    {
        sepia::SharedMemory::mapWrite( m_fd, &m_memoryPool );
    }

    if( m_created )
    {
        std::cout << "SHM: Created" << std::endl;
        m_header = new (m_memoryPool) DataBuffer::header_t();
        m_locks = new ( m_memoryPool + locksOffset() ) ElementLock[ count ]();
        for( unsigned int i = 0; i < count; i++ )
        {
            m_locks[ i ].attach();
        }

        // storing properties
        m_header->current_index = 0;
        m_header->removed = 0;
        m_header->owner = me;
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
        m_locks = static_cast<ElementLock*>( static_cast<void*>( m_memoryPool + locksOffset() ) );
        std::cout << "header elements: " << m_header->elements << std::endl;
        // Taken over from an earlier writer: free what processes that have exited (e.g. that writer) still hold.
        std::atomic_ref<uint32_t>( m_header->removed ).store( 0 );
        for( unsigned int i = 0; i < m_header->elements; i++ )
        {
            m_locks[ i ].attach();
            m_locks[ i ].reclaim();
        }
    }
    // Set last, so readers open the buffer only when the header and the element locks are complete.
    std::atomic_ref<uint32_t>( m_header->ready ).store( sm_readyMagic, std::memory_order_release );
}

DataBuffer::DataBuffer( std::string a_name ) : DataBuffer( a_name, -1 )
{
}

DataBuffer::DataBuffer( std::string a_name, int a_timeoutMs ) : m_memoryPool( NULL )
                                                              , m_name( a_name )
                                                              , m_header( NULL )
                                                              , m_locks( NULL )
                                                              , m_fd( sepia::SharedMemory::sm_none )
                                                              , m_created( false )
{
    // Retried every 100 ms until the timeout: the buffer may not exist yet, or its creator may not have set it up
    // yet (the file exists before it has its size, header and element locks).
    for( int waited = 0; ; waited += 100 )
    {
        if( sepia::SharedMemory::open( m_name, &m_fd ) )
        {
            const std::size_t size = sepia::SharedMemory::size( m_fd );
            if( size >= sizeof( header_t ) )
            {
                sepia::SharedMemory::mapWrite( m_fd, &m_memoryPool );
                header_t* header = static_cast<header_t*>( static_cast<void*>( m_memoryPool ) );
                if( std::atomic_ref<uint32_t>( header->ready ).load( std::memory_order_acquire ) == sm_readyMagic
                    && size >= layoutSize( header->elements, header->elem_size ) )
                {
                    m_header = header;
                    m_locks = static_cast<ElementLock*>( static_cast<void*>( m_memoryPool + locksOffset() ) );
                    for( unsigned int i = 0; i < m_header->elements; i++ )
                    {
                        m_locks[ i ].attach();
                    }
                    break;
                }

                sepia::SharedMemory::unmap( m_fd, m_memoryPool );
                m_memoryPool = NULL;
            }

            sepia::SharedMemory::closeHandle( m_fd );
        }

        if( a_timeoutMs >= 0 && waited >= a_timeoutMs )
        {
            return;
        }

        std::this_thread::sleep_for( 100ms );
    }
}

void DataBuffer::refuse( uint32_t a_owner )
{
    if( m_memoryPool )
    {
        sepia::SharedMemory::unmap( m_fd, m_memoryPool );
        m_memoryPool = NULL;
    }
    sepia::SharedMemory::closeHandle( m_fd );
    throw std::runtime_error( "SepiaStream: stream " + m_name + " already has a writer (process " + std::to_string( a_owner ) + ")" );
}

DataBuffer::~DataBuffer()
{
    if( m_writer && m_header )
    {
        // Given up, so the next writer takes the buffer over without waiting for this process to exit.
        uint32_t me = process::id();
        std::atomic_ref<uint32_t>( m_header->owner ).compare_exchange_strong( me, 0 );
    }

    if( m_header && m_locks )
    {
        for( unsigned int i = 0; i < m_header->elements; i++ )
        {
            m_locks[ i ].detach();
        }
    }

    if( m_memoryPool )
    {
        sepia::SharedMemory::unmap( m_fd, m_memoryPool );
    }

    sepia::SharedMemory::closeHandle( m_fd );
}

bool DataBuffer::isOpen() const
{
    return m_header != NULL;
}

bool DataBuffer::isRemoved() const
{
    return m_header && std::atomic_ref<uint32_t>( m_header->removed ).load() != 0;
}

void DataBuffer::get( unsigned int index, elem_t& elem )
{
    if( index < m_header->elements )
    {
        void* addr = static_cast<void*>( m_memoryPool + locksOffset() + m_header->elements * sizeof( ElementLock )
                                         + index * ( m_header->elem_size + sizeof( info_t ) ) );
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

        if( old_index >= m_header->elements || !m_locks[ old_index ].takeRead( -1, m_header->removed ) )
        {
            continue;
        }

        get( old_index, element );

        if( m_header->current_index == old_index )
        {
            //
            if( !element.info->complete )
            {
                std::cerr << "WARNING: The last writer released the element but did not set complete flag." << std::endl;
                std::cerr << "         This is probably due to an application fault, waiting and retrying." << std::endl;
                releaseReadAccess( element );
                std::this_thread::sleep_for( 1s );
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
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds( a_timeoutMs );

    while( element.data == NULL )
    {
        int left = a_timeoutMs;
        if( a_timeoutMs >= 0 )
        {
            left = static_cast<int>( std::chrono::duration_cast<std::chrono::milliseconds>( deadline - std::chrono::steady_clock::now() ).count() );
            if( left < 0 )
            {
                return false;
            }
        }

        unsigned int index = m_header->current_index;

        if( index >= m_header->elements || !m_locks[ index ].takeRead( left, m_header->removed ) )
        {
            return false;
        }

        get( index, element );

        if( !element.info->complete )
        {
            // The writer released the element without publishing it (e.g. it closed): keep waiting.
            releaseReadAccess( element );
            std::this_thread::sleep_for( 10ms );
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

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds( a_timeoutMs );
    unsigned int published = m_header->last_published;

    if( published > 0 && published <= m_header->elements )
    {
        // The writer reuses an element only when no reader holds it, so it can only have started a new frame
        // in it if it went round the whole ring meanwhile; then the frame is not complete, and we wait instead.
        if( m_locks[ published - 1 ].takeRead( 0, m_header->removed ) )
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
            left = static_cast<int>( std::chrono::duration_cast<std::chrono::milliseconds>( deadline - std::chrono::steady_clock::now() ).count() );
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
        if( m_locks[ real_idx ].takeWrite( 0 ) )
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

    m_locks[ index ].takeWrite( -1 );
    m_header->current_index = index;
    get( index, element );
    element.info->complete = false;

}

void DataBuffer::releaseWriteAccess( elem_t& element )
{
    if( element.info )
    {
        //std::cerr << "releaseWriteAccess() " << element.info->index << std::endl;
        m_locks[ element.info->index ].releaseWrite();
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
        m_locks[ element.info->index ].releaseRead();
    }
    element.data = NULL;
    element.info = NULL;
}

void DataBuffer::remove()
{
    if( !m_writer || !m_header || std::atomic_ref<uint32_t>( m_header->owner ).load() != process::id() )
    {
        return;
    }

    // Readers still mapping it then stop waiting for frames that will not come.
    std::atomic_ref<uint32_t>( m_header->removed ).store( 1 );
    for( unsigned int i = 0; i < m_header->elements; i++ )
    {
        m_locks[ i ].wakeAll();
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
