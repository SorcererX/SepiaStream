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

#include "elementlock.h"
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <iostream>
#include <thread>
#include <signal.h>
#include <unistd.h>
#if defined( __linux__ )
#include <linux/futex.h>
#include <sys/syscall.h>
#elif defined( __FreeBSD__ )
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/umtx.h>
#include <sys/user.h>
#elif defined( __APPLE__ )
#include <Availability.h>
#if __MAC_OS_X_VERSION_MIN_REQUIRED < 140400
#error "SepiaStream: needs macOS 14.4 or newer (os_sync_wait_on_address)"
#endif
#include <os/os_sync_wait_on_address.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#else
#error "SepiaStream: element locks need a way to wait on shared memory on this system (Linux, FreeBSD, macOS)"
#endif

namespace sepia
{
    namespace
    {
        // How long a waiter sleeps before it checks whether the holders still exist.
        constexpr int sm_reclaimMs = 250;

        std::atomic_ref< uint32_t > at( uint32_t& a_value )
        {
            return std::atomic_ref< uint32_t >( a_value );
        }

        // The platform part: waiting on and waking a word in shared memory, between processes. waitWord returns when
        // the word is no longer a_expected, after a wakeWord, after a_timeoutMs, or spuriously; callers check again.
#if defined( __linux__ )
        // A shared futex (no FUTEX_PRIVATE_FLAG): the word is in memory mapped by several processes.
        void waitWord( uint32_t& a_word, uint32_t a_expected, int a_timeoutMs )
        {
            timespec timeout{ a_timeoutMs / 1000, ( a_timeoutMs % 1000 ) * 1000000L };
            syscall( SYS_futex, &a_word, FUTEX_WAIT, a_expected, &timeout, nullptr, 0 );
        }

        void wakeWord( uint32_t& a_word )
        {
            syscall( SYS_futex, &a_word, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0 );
        }
#elif defined( __FreeBSD__ )
        // umtx without the _PRIVATE variants, which work across processes. The timeout is relative (no flags).
        void waitWord( uint32_t& a_word, uint32_t a_expected, int a_timeoutMs )
        {
            _umtx_time timeout{};
            timeout._timeout = { a_timeoutMs / 1000, ( a_timeoutMs % 1000 ) * 1000000L };
            timeout._clockid = CLOCK_MONOTONIC;
            _umtx_op( &a_word, UMTX_OP_WAIT_UINT, a_expected, reinterpret_cast< void* >( sizeof( timeout ) ), &timeout );
        }

        void wakeWord( uint32_t& a_word )
        {
            _umtx_op( &a_word, UMTX_OP_WAKE, INT_MAX, nullptr, nullptr );
        }
#elif defined( __APPLE__ )
        // os_sync_wait_on_address with the SHARED flags, which work across processes (macOS 14.4 and newer).
        void waitWord( uint32_t& a_word, uint32_t a_expected, int a_timeoutMs )
        {
            os_sync_wait_on_address_with_timeout( &a_word, a_expected, sizeof( uint32_t ), OS_SYNC_WAIT_ON_ADDRESS_SHARED,
                                                  OS_CLOCK_MACH_ABSOLUTE_TIME, static_cast< uint64_t >( a_timeoutMs ) * 1000000 );
        }

        void wakeWord( uint32_t& a_word )
        {
            os_sync_wake_by_address_all( &a_word, sizeof( uint32_t ), OS_SYNC_WAKE_BY_ADDRESS_SHARED );
        }
#endif

        // True if the process has exited but is not yet reaped by its parent (kill() still finds it). False when
        // the system does not say, so a holder is only freed when it is known to be gone.
        bool zombie( uint32_t a_pid )
        {
#if defined( __linux__ )
            char path[ 32 ];
            std::snprintf( path, sizeof( path ), "/proc/%u/stat", a_pid );
            FILE* file = std::fopen( path, "r" );
            if( !file )
            {
                return errno == ENOENT;
            }

            char text[ 512 ];
            const std::size_t length = std::fread( text, 1, sizeof( text ) - 1, file );
            std::fclose( file );
            text[ length ] = '\0';
            // "pid (name) state ...": the name may contain spaces and parentheses, so look after the last ')'.
            for( std::size_t i = length; i > 0; i-- )
            {
                if( text[ i - 1 ] == ')' )
                {
                    const char state = i + 1 < length ? text[ i + 1 ] : '?';
                    return state == 'Z' || state == 'X';
                }
            }

            return false;
#else
            int mib[ 4 ] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast< int >( a_pid ) };
            kinfo_proc info{};
            std::size_t size = sizeof( info );
            if( sysctl( mib, 4, &info, &size, nullptr, 0 ) != 0 || size < sizeof( info ) )
            {
                return false;
            }
#if defined( __FreeBSD__ )
            return info.ki_stat == SZOMB;
#else
            return info.kp_proc.p_stat == SZOMB;
#endif
#endif
        }
    }

    namespace process
    {
        uint32_t id()
        {
            return static_cast< uint32_t >( getpid() );
        }

        // PIDs are not reused quickly, so a PID that is alive is taken to be the holder itself.
        bool alive( uint32_t a_pid, bool a_thorough )
        {
            if( a_pid == id() )
            {
                return true;
            }

            if( kill( static_cast< pid_t >( a_pid ), 0 ) != 0 && errno == ESRCH )
            {
                return false;
            }

            return !a_thorough || !zombie( a_pid );
        }
    }

    bool ElementLock::addReader()
    {
        for( uint32_t& slot : m_readers )
        {
            uint32_t free = 0;
            if( at( slot ).compare_exchange_strong( free, process::id() ) )
            {
                return true;
            }
        }

        return false;
    }

    bool ElementLock::removeReader()
    {
        for( uint32_t& slot : m_readers )
        {
            uint32_t mine = process::id();
            if( at( slot ).compare_exchange_strong( mine, 0 ) )
            {
                return true;
            }
        }

        return false;
    }

    bool ElementLock::hasReaders()
    {
        for( uint32_t& slot : m_readers )
        {
            if( at( slot ).load() != 0 )
            {
                return true;
            }
        }

        return false;
    }

    void ElementLock::released()
    {
        at( m_seq ).fetch_add( 1 );
        wakeWord( m_seq );
    }

    bool ElementLock::sleep( uint32_t a_seq, bool a_forever, Clock::time_point a_deadline )
    {
        int slice = sm_reclaimMs;
        if( !a_forever )
        {
            const auto left = std::chrono::duration_cast< std::chrono::milliseconds >( a_deadline - Clock::now() ).count();
            if( left <= 0 )
            {
                return false;
            }

            slice = static_cast< int >( std::min< long long >( left, sm_reclaimMs ) );
        }

        waitWord( m_seq, a_seq, slice );
        if( at( m_seq ).load() == a_seq )
        {
            reclaim();
        }

        return true;
    }

    bool ElementLock::takeRead( int a_timeoutMs, uint32_t& a_removed )
    {
        const bool forever = a_timeoutMs < 0;
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds( forever ? 0 : a_timeoutMs );
        while( true )
        {
            if( at( a_removed ).load() != 0 )
            {
                // Nothing can arrive in a removed buffer: wait out the timeout as if no frame came.
                if( forever )
                {
                    std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
                }
                else
                {
                    std::this_thread::sleep_until( deadline );
                }

                return false;
            }

            const uint32_t seq = at( m_seq ).load();
            if( at( m_writer ).load() == 0 && addReader() )
            {
                // Checked again after the hold is visible: a writer that took the flag meanwhile sees the hold and
                // waits.
                if( at( m_writer ).load() == 0 )
                {
                    return true;
                }

                removeReader();
                released();
            }

            if( a_timeoutMs == 0 || !sleep( seq, forever, deadline ) )
            {
                return false;
            }
        }
    }

    void ElementLock::releaseRead()
    {
        if( !removeReader() )
        {
            std::cerr << "SHM: released a read lock this process did not hold" << std::endl;
        }

        released();
    }

    bool ElementLock::takeWrite( int a_timeoutMs )
    {
        const bool forever = a_timeoutMs < 0;
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds( forever ? 0 : a_timeoutMs );
        const uint32_t me = process::id();
        // A try (a_timeoutMs 0) that finds the element held checks at once whether the holders still exist, so a
        // crashed reader's element is not skipped until a wait times out.
        bool checked = false;
        while( true )
        {
            const uint32_t seq = at( m_seq ).load();
            uint32_t none = 0;
            if( at( m_writer ).compare_exchange_strong( none, me ) )
            {
                break;
            }

            if( a_timeoutMs == 0 && !checked )
            {
                checked = true;
                if( reclaim( false ) )
                {
                    continue;
                }
            }

            if( a_timeoutMs == 0 || !sleep( seq, forever, deadline ) )
            {
                return false;
            }
        }

        // Holding the flag keeps new readers out; wait for the ones there to leave.
        while( true )
        {
            const uint32_t seq = at( m_seq ).load();
            if( !hasReaders() )
            {
                return true;
            }

            if( a_timeoutMs == 0 && !checked )
            {
                checked = true;
                if( reclaim( false ) )
                {
                    continue;
                }
            }

            if( a_timeoutMs == 0 || !sleep( seq, forever, deadline ) )
            {
                at( m_writer ).store( 0 );
                released();
                return false;
            }
        }
    }

    void ElementLock::releaseWrite()
    {
        at( m_writer ).store( 0 );
        released();
    }

    void ElementLock::wakeAll()
    {
        released();
    }

    bool ElementLock::reclaim( bool a_thorough )
    {
        bool freed = false;
        uint32_t writer = at( m_writer ).load();
        if( writer != 0 && !process::alive( writer, a_thorough ) && at( m_writer ).compare_exchange_strong( writer, 0 ) )
        {
            std::cerr << "SHM: freed an element held for writing by process " << writer << ", which has exited" << std::endl;
            freed = true;
        }

        for( uint32_t& slot : m_readers )
        {
            uint32_t pid = at( slot ).load();
            if( pid != 0 && !process::alive( pid, a_thorough ) && at( slot ).compare_exchange_strong( pid, 0 ) )
            {
                std::cerr << "SHM: freed an element held for reading by process " << pid << ", which has exited" << std::endl;
                freed = true;
            }
        }

        if( freed )
        {
            released();
        }

        return freed;
    }

}
