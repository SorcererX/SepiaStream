#ifndef SEPIA_WRITER_H
#define SEPIA_WRITER_H
#include <string>
#include <sepia/stream.h>

namespace sepia
{
class Writer : public Stream
{
public:
    // a_buffers: frames in the ring buffer; a reader holds one while it reads, the writer fills another.
    // Throws std::system_error (EWOULDBLOCK) if another writer holds this stream.
    Writer( const std::string& name, uint32_t images, uint32_t width, uint32_t height, uint32_t bpp, uint32_t a_buffers = 16 );
    ~Writer();
    Writer( const Writer& ) = delete;
    Writer& operator=( const Writer& ) = delete;
    bool setSize( std::size_t id, uint32_t width, uint32_t height, uint32_t bpp );
    void copyWrite( std::size_t id, char* address );
    void update();
    // Remove the stream when the writer is destroyed. By default it stays, so readers keep it across a restart
    // of the writer (which then reuses it); removing it frees its memory.
    void setRemoveOnExit( bool a_remove );

private:
    std::vector< image_header_t > m_headers;
    elem_t m_previousElement;
    bool m_removeOnExit = false;
};
}

#endif // SEPIA_WRITER_H
