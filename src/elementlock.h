#ifndef SEPIA_ELEMENTLOCK_H
#define SEPIA_ELEMENTLOCK_H
#include <chrono>
#include <cstdint>
#include <type_traits>

namespace sepia
{

    // The lock of one element of a DataBuffer, kept in the shared memory with it: either one writer, or up to
    // sm_readerSlots read holds. Holders are recorded by process ID, not by thread, so any thread of a process may
    // release what another thread of it took. A hold of a process that has exited (e.g. crashed) is freed by the
    // next process that needs the element, as SEM_UNDO did for the SysV semaphores. A process that hangs while
    // holding the element still blocks it.
    //
    // Processes use the lock in the memory the creator set up, without constructing it: it has no virtual functions
    // and a trivial constructor and destructor, and the creator zeroes it (value-initialisation). Every process that
    // uses the lock calls attach() first (the creator too) and detach() when done.
    class alignas( 64 ) ElementLock
    {
    public:
        // Opens (attach) and closes (detach) what this process needs to wait on the lock: on Windows the named
        // semaphore, whose name the first attach after the creator zeroed the lock chooses; nothing elsewhere. Each
        // attach needs a detach.
        void attach();
        void detach();

        // Takes a read hold. a_timeoutMs: 0 tries once, negative waits forever. False on timeout, or when the buffer
        // is marked removed (a_removed non-zero); then the timeout is waited out, so callers that retry do not spin.
        bool takeRead( int a_timeoutMs, uint32_t& a_removed );
        void releaseRead();
        // Takes the element for writing once no reader holds it; new readers wait meanwhile. a_timeoutMs as for
        // takeRead.
        bool takeWrite( int a_timeoutMs );
        void releaseWrite();
        // Wakes every thread waiting on the lock (e.g. after the buffer is marked removed).
        void wakeAll();
        // Frees the holds of processes that have exited. a_thorough also finds zombies (exited, not yet reaped), which
        // costs a look in the process table; without it only processes that no longer exist are found. True if it
        // freed any.
        bool reclaim( bool a_thorough = true );

    protected:
        static constexpr int sm_readerSlots = 16;
        using Clock = std::chrono::steady_clock;

        bool addReader();
        bool removeReader();
        bool hasReaders();
        // Waits until the lock changes (from a_seen) or a slice or the deadline passes. False once the deadline has
        // passed. A slice that ends without a change frees the holds of processes that have exited.
        bool sleep( uint32_t a_seen, bool a_forever, Clock::time_point a_deadline );

        // The word waiters sleep on, changed by every release (the platform part, WaitWord in elementlock.cpp, works
        // on these three).
        uint32_t m_seq;
        // Threads waiting on m_seq: a release with no waiters makes no system call. A waiter that crashes leaves it
        // too high, which costs wake calls nobody needs (and on Windows a few spurious wakeups, see elementlock.cpp).
        uint32_t m_waiters;
        // Random, chosen by the first attach(); 0 until then: names the semaphore waiters sleep on (Windows, where
        // waiting on an address works only within one process).
        uint64_t m_waitKey;
        // Process ID of the writer holding the element, or 0.
        uint32_t m_writer;
        // Process ID of each read hold; 0 is a free slot.
        uint32_t m_readers[ sm_readerSlots ];
    };

    static_assert( std::is_standard_layout_v< ElementLock > && std::is_trivially_default_constructible_v< ElementLock > && std::is_trivially_destructible_v< ElementLock >,
                   "ElementLock lives in shared memory: no virtual functions, trivial constructor and destructor" );

    // The processes that hold locks (differs between the systems).
    namespace process
    {
        // The ID of the calling process, as the locks record it.
        uint32_t id();
        // False only if the process has exited: it does not exist, or (a_thorough) it is a zombie.
        bool alive( uint32_t a_pid, bool a_thorough = true );
    }

}
#endif // SEPIA_ELEMENTLOCK_H
