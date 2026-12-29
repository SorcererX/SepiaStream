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

class Semaphore;
typedef struct {
    info_t* info;
    char* data;
} elem_t;

class DataBuffer
{
public:

    typedef struct {
        key_t sem_key;
        unsigned int current_index;
        unsigned int elements;
        // Index + 1 of the element published last; 0 until the first publish.
        unsigned int last_published;
        std::size_t elem_size;
        // Frames published so far: the sequence of the newest frame.
        uint64_t published_count;
        // sm_readyMagic once the creator has set up the header and the semaphores; readers wait for it.
        uint32_t ready;
    } header_t;

    static constexpr uint32_t sm_readyMagic = 0x53455049; // "SEPI"

    DataBuffer( std::string a_name );
    // Opens an existing buffer, retrying until a_timeoutMs has passed (a negative timeout retries forever).
    // isOpen() tells whether it succeeded.
    DataBuffer( std::string a_name, int a_timeoutMs );
    DataBuffer( std::string a_name, unsigned int count, std::size_t elem_size );
    ~DataBuffer();
    DataBuffer( const DataBuffer& ) = delete;
    DataBuffer& operator=( const DataBuffer& ) = delete;

    bool isOpen() const;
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
    // Removes the buffer's name and semaphores from the system. Readers that have it mapped keep their mapping;
    // their waits then time out.
    void remove();

    unsigned int getElementSize();
    unsigned int getElementCount();

protected:
    void get( unsigned int index, elem_t& elem );

private:
    char* m_memoryPool;
    std::string m_name;
    DataBuffer::header_t* m_header;
    sepia::Semaphore* m_semaphore;
    int m_fd;
    bool m_created;
};


}
#endif // SEPIA_DATABUFFER_H
