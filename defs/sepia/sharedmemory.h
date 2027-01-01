#ifndef SEPIA_SHAREDMEMORY_H
#define SEPIA_SHAREDMEMORY_H
#include <cstdint>
#include <cstdlib>
#include <string>

namespace sepia {

// Named shared memory: POSIX shm_open on Linux, FreeBSD and macOS; a file mapping backed by the page file on Windows.
class SharedMemory
{
public:
    // A file descriptor, or a HANDLE on Windows.
    using Handle = std::intptr_t;
    static constexpr Handle sm_none = -1;

    // Creates the object with a size of bytes and returns true, or opens the one that exists and returns false.
    static bool init( std::string& name, std::size_t bytes, Handle* handle );
    static bool open( std::string& name, Handle* handle );
    // The size of the object; 0 if not known yet (on POSIX the creator sets it after creating the object). On
    // Windows rounded up to whole pages.
    static std::size_t size( Handle handle );
    static void mapWrite( Handle handle, char **address );
    static void mapRead(  Handle handle, char **address );
    static void unmap( Handle handle, void* address );
    // Closes the handle (if open) and sets it to sm_none.
    static void closeHandle( Handle& handle );
    // Removes the name, so the next init creates a new object; processes that have it mapped keep their mapping.
    // On Windows the object goes away when the last process closes it, so this does nothing there.
    static void close( std::string& name );
private:
    SharedMemory() = delete;
};

}
#endif // SEPIA_SHAREDMEMORY_H
