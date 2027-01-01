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
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <iostream>
#include <thread>
#if defined( _WIN32 )
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mutex>
#include <random>
#include <unordered_map>
#elif defined( __linux__ )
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
#error "SepiaStream: element locks need a way to wait on shared memory on this system (Linux, FreeBSD, macOS, Windows)"
#endif
#if !defined( _WIN32 )
#include <signal.h>
#include <unistd.h>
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

#if defined( _WIN32 )
        // A new key for a wait word: random, and mixed with the process, the time and a counter, in case the random
        // device is a poor one. Never 0, which marks a word without a key.
        uint64_t newKey()
        {
            static std::atomic< uint64_t > counter{ 0 };
            std::random_device device;
            uint64_t key = ( static_cast< uint64_t >( device() ) << 32 ) ^ device();
            key ^= static_cast< uint64_t >( std::chrono::steady_clock::now().time_since_epoch().count() );
            key ^= static_cast< uint64_t >( process::id() ) << 40;
            key += counter.fetch_add( 1 ) * 0x9e3779b97f4a7c15ULL;
            // splitmix64's finaliser, so keys made close together differ in every bit.
            key = ( key ^ ( key >> 30 ) ) * 0xbf58476d1ce4e5b9ULL;
            key = ( key ^ ( key >> 27 ) ) * 0x94d049bb133111ebULL;
            key ^= key >> 31;
            return key != 0 ? key : 1;
        }

        // WaitOnAddress works only within one process, so waiters sleep on a named semaphore per wait word instead. A
        // change adds a count per waiter. Counts nobody takes (from waiters that timed out meanwhile, several changes
        // during one wait, or a waiter that crashed and left m_waiters too high) each cause one spurious wakeup later;
        // the maximum count keeps them from piling up, so a waiter never spins through more than that many. The
        // handles are per process, kept here by the word's key and counted by attach/detach.
        constexpr LONG sm_semaphoreMax = 1024;

        struct Semaphore
        {
            HANDLE handle = NULL;
            int users = 0;
            // A failure to open it was reported (once: the waits keep trying).
            bool reported = false;
        };

        std::mutex& semaphoresMutex()
        {
            static std::mutex mutex;
            return mutex;
        }

        std::unordered_map< uint64_t, Semaphore >& semaphores()
        {
            static std::unordered_map< uint64_t, Semaphore > map;
            return map;
        }

        // Opens the entry's semaphore if it is not open yet. With semaphoresMutex() held.
        void openSemaphore( Semaphore& a_entry, uint64_t a_key )
        {
            if( a_entry.handle != NULL )
            {
                return;
            }

            char name[ 64 ];
            std::snprintf( name, sizeof( name ), "Local\\sepia.lock.%016llx", static_cast< unsigned long long >( a_key ) );
            a_entry.handle = CreateSemaphoreA( NULL, 0, sm_semaphoreMax, name );
            if( a_entry.handle == NULL && !a_entry.reported )
            {
                a_entry.reported = true;
                std::cerr << "SHM: could not open semaphore " << name << ", error " << GetLastError()
                          << "; waiting on the lock by polling" << std::endl;
            }
        }

        // The handle for a word; opened here if the process did not attach (it is then kept until exit).
        HANDLE semaphore( uint64_t a_key )
        {
            std::lock_guard< std::mutex > lock( semaphoresMutex() );
            Semaphore& entry = semaphores()[ a_key ];
            openSemaphore( entry, a_key );
            return entry.handle;
        }
#else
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
#endif
    }

    namespace process
    {
        uint32_t id()
        {
#if defined( _WIN32 )
            return static_cast< uint32_t >( GetCurrentProcessId() );
#else
            return static_cast< uint32_t >( getpid() );
#endif
        }

        // On Linux, FreeBSD and macOS PIDs are not reused quickly, so a PID that is alive is taken to be the holder
        // itself. Windows reuses them sooner: a crashed holder whose ID a new process got meanwhile counts as alive,
        // and its element stays held (and skipped by the writer) until that process exits.
        bool alive( uint32_t a_pid, bool a_thorough )
        {
            if( a_pid == id() )
            {
                return true;
            }

#if defined( _WIN32 )
            // A process that has exited but whose handle is still open somewhere counts as exited, so a_thorough is
            // not needed.
            (void)a_thorough;
            HANDLE handle = OpenProcess( SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, a_pid );
            if( handle == NULL )
            {
                // No such process; another error (e.g. access denied) means it exists.
                return GetLastError() != ERROR_INVALID_PARAMETER;
            }

            const bool running = WaitForSingleObject( handle, 0 ) == WAIT_TIMEOUT;
            CloseHandle( handle );
            return running;
#else
            if( kill( static_cast< pid_t >( a_pid ), 0 ) != 0 && errno == ESRCH )
            {
                return false;
            }

            return !a_thorough || !zombie( a_pid );
#endif
        }
    }

    namespace
    {
        // A view of the word waiters sleep on, with the lock's count of waiters and its key: the part that differs
        // between the systems (a futex on Linux, umtx on FreeBSD, os_sync_wait_on_address on macOS, a named semaphore
        // on Windows). The fields stay in the lock, in the shared memory; this only works on them.
        class WaitWord
        {
        public:
            WaitWord( uint32_t& a_value, uint32_t& a_waiters, uint64_t& a_key ) : m_value( a_value ), m_waiters( a_waiters ), m_key( a_key )
            {
            }

            // Opens (attach) and closes (detach) the named semaphore on Windows; the first attach after the creator
            // zeroed the lock chooses its name. Nothing elsewhere.
            void attach()
            {
#if defined( _WIN32 )
                // Readers attach only once the buffer is ready, so they always find the key set.
                uint64_t none = 0;
                std::atomic_ref< uint64_t >( m_key ).compare_exchange_strong( none, newKey() );

                std::lock_guard< std::mutex > lock( semaphoresMutex() );
                Semaphore& entry = semaphores()[ m_key ];
                openSemaphore( entry, m_key );
                entry.users++;
#endif
            }

            void detach()
            {
#if defined( _WIN32 )
                std::lock_guard< std::mutex > lock( semaphoresMutex() );
                auto entry = semaphores().find( m_key );
                if( entry != semaphores().end() && --entry->second.users <= 0 )
                {
                    if( entry->second.handle != NULL )
                    {
                        CloseHandle( entry->second.handle );
                    }

                    semaphores().erase( entry );
                }
#endif
            }

            // The current value: read it before checking the state, then wait() with it.
            uint32_t value()
            {
                return at( m_value ).load();
            }

            // Changes the value and wakes the threads waiting.
            void changed()
            {
                // The value is changed before the waiters are counted, and wait() counts itself before the value is
                // checked: either the waiter sees the change, or this sees the waiter.
                at( m_value ).fetch_add( 1 );
                if( at( m_waiters ).load() != 0 )
                {
                    systemWake();
                }
            }

            // Waits until the value is no longer a_seen, a changed() or a_timeoutMs passes, or spuriously; callers
            // check again.
            void wait( uint32_t a_seen, int a_timeoutMs )
            {
                at( m_waiters ).fetch_add( 1 );
                systemWait( a_seen, a_timeoutMs );
                at( m_waiters ).fetch_sub( 1 );
            }

        private:
            // The system's wait, which checks the value against a_seen (here on Windows).
            void systemWait( uint32_t a_seen, int a_timeoutMs )
            {
#if defined( _WIN32 )
                if( value() == a_seen )
                {
                    // Without a semaphore (it could not be opened; the next wait tries again), poll: sleeping out the
                    // slice instead of returning at once, which would make the callers spin.
                    const HANDLE handle = semaphore( m_key );
                    if( handle == NULL || WaitForSingleObject( handle, static_cast< DWORD >( a_timeoutMs ) ) == WAIT_FAILED )
                    {
                        Sleep( static_cast< DWORD >( a_timeoutMs ) );
                    }
                }
#elif defined( __linux__ )
                // A shared futex (no FUTEX_PRIVATE_FLAG): the word is in memory mapped by several processes.
                timespec timeout{ a_timeoutMs / 1000, ( a_timeoutMs % 1000 ) * 1000000L };
                syscall( SYS_futex, &m_value, FUTEX_WAIT, a_seen, &timeout, nullptr, 0 );
#elif defined( __FreeBSD__ )
                // umtx without the _PRIVATE variants, which work across processes. The timeout is relative (no flags).
                _umtx_time timeout{};
                timeout._timeout = { a_timeoutMs / 1000, ( a_timeoutMs % 1000 ) * 1000000L };
                timeout._clockid = CLOCK_MONOTONIC;
                _umtx_op( &m_value, UMTX_OP_WAIT_UINT, a_seen, reinterpret_cast< void* >( sizeof( timeout ) ), &timeout );
#elif defined( __APPLE__ )
                // os_sync_wait_on_address with the SHARED flags, which work across processes (macOS 14.4 and newer).
                os_sync_wait_on_address_with_timeout( &m_value, a_seen, sizeof( uint32_t ), OS_SYNC_WAIT_ON_ADDRESS_SHARED,
                                                      OS_CLOCK_MACH_ABSOLUTE_TIME, static_cast< uint64_t >( a_timeoutMs ) * 1000000 );
#endif
            }

            void systemWake()
            {
#if defined( _WIN32 )
                // A count per waiter, so each one wakes. It fails (and adds nothing) when that would pass the maximum:
                // then the count is already high enough to wake them all, unless there are about half as many waiters
                // as the maximum or more; any left over wake at the end of their slice.
                const uint32_t waiters = at( m_waiters ).load();
                const HANDLE handle = semaphore( m_key );
                if( waiters != 0 && handle != NULL )
                {
                    ReleaseSemaphore( handle, static_cast< LONG >( std::min< uint32_t >( waiters, sm_semaphoreMax ) ), NULL );
                }
#elif defined( __linux__ )
                syscall( SYS_futex, &m_value, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0 );
#elif defined( __FreeBSD__ )
                _umtx_op( &m_value, UMTX_OP_WAKE, INT_MAX, nullptr, nullptr );
#elif defined( __APPLE__ )
                os_sync_wake_by_address_all( &m_value, sizeof( uint32_t ), OS_SYNC_WAKE_BY_ADDRESS_SHARED );
#endif
            }

            uint32_t& m_value;
            uint32_t& m_waiters;
            uint64_t& m_key;
        };
    }

    void ElementLock::attach()
    {
        WaitWord( m_seq, m_waiters, m_waitKey ).attach();
    }

    void ElementLock::detach()
    {
        WaitWord( m_seq, m_waiters, m_waitKey ).detach();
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

    bool ElementLock::sleep( uint32_t a_seen, bool a_forever, Clock::time_point a_deadline )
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

        WaitWord changes( m_seq, m_waiters, m_waitKey );
        changes.wait( a_seen, slice );
        if( changes.value() == a_seen )
        {
            reclaim();
        }

        return true;
    }

    bool ElementLock::takeRead( int a_timeoutMs, uint32_t& a_removed )
    {
        WaitWord changes( m_seq, m_waiters, m_waitKey );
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

            const uint32_t seen = changes.value();
            if( at( m_writer ).load() == 0 && addReader() )
            {
                // Checked again after the hold is visible: a writer that took the flag meanwhile sees the hold and
                // waits.
                if( at( m_writer ).load() == 0 )
                {
                    return true;
                }

                removeReader();
                changes.changed();
            }

            if( a_timeoutMs == 0 || !sleep( seen, forever, deadline ) )
            {
                return false;
            }
        }
    }

    void ElementLock::releaseRead()
    {
        WaitWord changes( m_seq, m_waiters, m_waitKey );
        if( !removeReader() )
        {
            std::cerr << "SHM: released a read lock this process did not hold" << std::endl;
        }

        changes.changed();
    }

    bool ElementLock::takeWrite( int a_timeoutMs )
    {
        WaitWord changes( m_seq, m_waiters, m_waitKey );
        const bool forever = a_timeoutMs < 0;
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds( forever ? 0 : a_timeoutMs );
        const uint32_t me = process::id();
        // A try (a_timeoutMs 0) that finds the element held checks at once whether the holders still exist, so a
        // crashed reader's element is not skipped until a wait times out.
        bool checked = false;
        while( true )
        {
            const uint32_t seen = changes.value();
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

            if( a_timeoutMs == 0 || !sleep( seen, forever, deadline ) )
            {
                return false;
            }
        }

        // Holding the flag keeps new readers out; wait for the ones there to leave.
        while( true )
        {
            const uint32_t seen = changes.value();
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

            if( a_timeoutMs == 0 || !sleep( seen, forever, deadline ) )
            {
                at( m_writer ).store( 0 );
                changes.changed();
                return false;
            }
        }
    }

    void ElementLock::releaseWrite()
    {
        WaitWord changes( m_seq, m_waiters, m_waitKey );
        at( m_writer ).store( 0 );
        changes.changed();
    }

    void ElementLock::wakeAll()
    {
        WaitWord changes( m_seq, m_waiters, m_waitKey );
        changes.changed();
    }

    bool ElementLock::reclaim( bool a_thorough )
    {
        WaitWord changes( m_seq, m_waiters, m_waitKey );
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
            changes.changed();
        }

        return freed;
    }

}
