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

#include <sepia/stream.h>
#include <sepia/databuffer.h>
#include <iostream>

namespace sepia
{
Stream::Stream( std::string name, uint32_t images, uint32_t width, uint32_t height, uint32_t bpp, uint32_t a_buffers )
{
    m_element.data = NULL;
    m_element.info = NULL;
    std::size_t required_size = sizeof( group_header_t ) + images * ( sizeof( image_header_t ) + width*height*bpp/8 );
    m_buffer = new sepia::DataBuffer( name, a_buffers, required_size );
}

Stream::Stream( std::string name )
{
    m_element.data = NULL;
    m_element.info = NULL;
    m_buffer = new sepia::DataBuffer( name );
}

Stream::Stream( std::string name, int a_timeoutMs )
{
    m_element.data = NULL;
    m_element.info = NULL;
    m_buffer = new sepia::DataBuffer( name, a_timeoutMs );
}

Stream::group_header_t* Stream::getGroupHeaderFromElement( char* element )
{
    if( element )
    {
        void* addr = static_cast< void* >( element );
        return static_cast< group_header_t* >( addr );
    }
    else
    {
        return NULL;
    }
}

Stream::group_header_t* Stream::getGroupHeader()
{
    return getGroupHeaderFromElement( m_element.data );
}


char* Stream::getHeaderAddressFromElement( char* element, std::size_t id )
{
    if( element )
    {
        return element + sizeof( group_header_t ) + id * ( sizeof( image_header_t ) + getGroupHeaderFromElement( element )->max_size );
    }
    else
    {
        return NULL;
    }
}

char* Stream::getHeaderAddress( std::size_t id )
{
    // No element is held (e.g. a reader that timed out): no image.
    if( getGroupHeader() && id < getGroupHeader()->count )
    {
        return getHeaderAddressFromElement( m_element.data, id );
    }
    else
    {
        return NULL;
    }
}


char* Stream::getAddress( std::size_t id )
{
    char* hdr = getHeaderAddress( id );

    if( hdr )
    {
        return hdr + sizeof( image_header_t );
    }
    else
    {
        return NULL;
    }
}

Stream::image_header_t* Stream::getHeader( std::size_t id )
{
    char* hdr = getHeaderAddress( id );
    if( hdr )
    {
        void* address = static_cast< void* >( hdr );
        return static_cast< image_header_t* >( address );
    }
    else
    {
        return NULL;
    }
}

size_t Stream::getSize( std::size_t id )
{
    image_header_t* header = getHeader( id );
    if( header )
    {
        return header->size;
    }
    else
    {
        return 0;
    }
}

uint64_t Stream::getSequence() const
{
    return m_element.info ? m_element.info->sequence : 0;
}

size_t Stream::getMaxSize()
{
    group_header_t* header = getGroupHeader();
    return header ? header->max_size : 0;
}

bool Stream::setSize( std::size_t id, uint32_t size )
{
    image_header_t* header = getHeader( id );
    if( header )
    {
        if( size <= getGroupHeader()->max_size )
        {
            header->size = size;
            return true;
        }
    }
    return false;
}
}
