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

#include <sepia/reader.h>
#include <sepia/databuffer.h>
namespace sepia
{
Reader::Reader( const std::string& name ) : Stream( name )
{
    m_buffer->getReadAccess( m_element );
}

Reader::Reader( const std::string& a_name, int a_timeoutMs ) : Stream( a_name, a_timeoutMs )
{
}

Reader::~Reader()
{
    release();
    delete m_buffer;
}

bool Reader::isOpen() const
{
    return m_buffer->isOpen();
}

bool Reader::isRemoved() const
{
    return m_buffer->isRemoved();
}

void Reader::update()
{
    m_buffer->releaseReadAccess( m_element );
    m_buffer->getReadAccess( m_element );
}

bool Reader::update( int a_timeoutMs )
{
    m_buffer->releaseReadAccess( m_element );
    return m_buffer->getReadAccess( m_element, a_timeoutMs );
}

bool Reader::latest( int a_timeoutMs )
{
    m_buffer->releaseReadAccess( m_element );
    return m_buffer->getLatestReadAccess( m_element, a_timeoutMs );
}

bool Reader::latest( int a_timeoutMs, uint64_t a_newerThan )
{
    m_buffer->releaseReadAccess( m_element );
    return m_buffer->getLatestReadAccess( m_element, a_timeoutMs, a_newerThan );
}

void Reader::release()
{
    m_buffer->releaseReadAccess( m_element );
}
}
