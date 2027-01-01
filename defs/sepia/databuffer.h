#ifndef SEPIA_DATABUFFER_H
#define SEPIA_DATABUFFER_H
#include <vector>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace sepia
{
typedef struct {
    unsigned int index;
    unsigned int size;
    bool complete;
    // Number of the frame in this element: 1 for the first frame published, then counting up; 0 before.
    uint64_t sequence;
} info_t;

class ElementLock;
typedef struct {
    info_t* info;
    char* data;
} elem_t;

class DataBuffer
{
public:

    typedef struct {
        unsigned int current_index;
        unsigned int elements;
        // Index + 1 of the element published last; 0 until the first publish.
        unsigned int last_published;
        std::size_t elem_size;
        // Frames published so far: the sequence of the newest frame.
        uint64_t published_count;
        // sm_readyMagic once the creator has set up the header and the element locks; readers wait for it.
        uint32_t ready;
        // Non-zero once the writer has removed the buffer: nothing more will be published in it.
        uint32_t removed;
        // Process ID of the writer that owns the buffer, or 0. A stream has one writer: another one is refused
        // while this process lives, and takes the buffer over once it has exited.
        uint32_t owner;
    } header_t;

    // "SEP3": the element locks in the shared memory, with a waiter count and a key (SEP2 had neither, SEPI had SysV
    // semaphores).
    static constexpr uint32_t sm_readyMagic = 0x53455033;

    DataBuffer( std::string a_name );
    // Opens an existing buffer, retrying until a_timeoutMs has passed (a negative timeout retries forever).
    // isOpen() tells whether it succeeded.
    DataBuffer( std::string a_name, int a_timeoutMs );
    // Creates the buffer for a writer, or takes over the one an exited writer left. Throws std::runtime_error if
    // a writer that is still running has it.
    DataBuffer( std::string a_name, unsigned int count, std::size_t elem_size );
    ~DataBuffer();
    DataBuffer( const DataBuffer& ) = delete;
    DataBuffer& operator=( const DataBuffer& ) = delete;

    bool isOpen() const;
    // The writer has removed the buffer (see header_t::removed).
    bool isRemoved() const;
    void getReadAccess( elem_t& element );
    // Waits up to a_timeoutMs (negative: forever) for the element the writer fills now. False on timeout.
    bool getReadAccess( elem_t& element, int a_timeoutMs );
    // Takes the element published last; if none is published yet, waits up to a_timeoutMs for the next one.
    bool getLatestReadAccess( elem_t& element, int a_timeoutMs );
    // The newest frame with a sequence above a_newerThan, waiting up to a_timeoutMs for one (negative: forever).
    bool getLatestReadAccess( elem_t& element, int a_timeoutMs, uint64_t a_newerThan );
    void getWriteAccess( elem_t& element );
    void releaseWriteAccess( elem_t& element );
    // Marks the element as complete and the latest one, then releases it to readers.
    void publish( elem_t& element );
    void releaseReadAccess( elem_t& element );
    // For the writer that owns the buffer: removes its name from the system and marks it removed. Readers that have
    // it mapped keep their mapping; their waits then time out. Does nothing for other DataBuffers.
    void remove();

    unsigned int getElementSize();
    unsigned int getElementCount();

protected:
    void get( unsigned int index, elem_t& elem );
    // Bytes of the buffer: the header, the element locks, then the elements (each its info_t and data).
    static std::size_t layoutSize( unsigned int a_count, std::size_t a_elemSize );
    static std::size_t locksOffset();
    // Unmaps and closes what the constructor opened, then throws: a running writer (a_owner) has the buffer.
    [[noreturn]] void refuse( uint32_t a_owner );

private:
    char* m_memoryPool;
    std::string m_name;
    DataBuffer::header_t* m_header;
    // In the shared memory, after the header: one per element.
    sepia::ElementLock* m_locks;
    // The shared memory object (sepia::SharedMemory::Handle: a file descriptor, or a HANDLE on Windows).
    std::intptr_t m_fd;
    bool m_created;
    // Made by the writer's constructor: it owns the buffer, and gives it up when destroyed.
    bool m_writer = false;
};


}
#endif // SEPIA_DATABUFFER_H
