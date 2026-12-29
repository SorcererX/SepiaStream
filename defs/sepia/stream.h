#ifndef SEPIA_STREAM_H
#define SEPIA_STREAM_H
#include <cstdint>
#include <cstdlib>
#include <string>
#include <sepia/databuffer.h>

namespace sepia
{
class Stream
{
public:
    struct group_header_t
    {
        uint32_t count;
        uint32_t max_size;
    };

    struct image_header_t
    {
        uint32_t size;
        uint32_t fourcc;
        uint32_t width;
        uint32_t height;
        uint32_t frame_number;
        uint32_t frame_counter;
        uint32_t tv_sec;
        uint32_t tv_usec;
        uint32_t gpi_level;
        uint32_t black_level;
        uint32_t bpp;
        uint32_t channels;
        // Where the image is on the sensor: its top left pixel, in pixels at its binning (0, 0 when unknown).
        uint32_t offset_x;
        uint32_t offset_y;
        // The binning the image was taken with (2: 2x2), or 0 when unknown.
        uint32_t binning;
        // The bits of each sample the sensor gives (12: 0 to 4095), or 0 when unknown; and how far they are shifted
        // up in the sample (4: 12 bits at the top of 16, as ZWO's RAW16). The white level is
        // ( ( 1 << bit_depth ) - 1 ) << bit_shift.
        uint32_t bit_depth;
        uint32_t bit_shift;
    };

    char* getAddress( std::size_t id );
    std::size_t getSize( std::size_t id );
    std::size_t getMaxSize();
    // Sequence of the frame held: 1 for the first frame the writer published, then counting up (gaps are frames
    // this reader skipped); 0 when no frame is held.
    uint64_t getSequence() const;
    image_header_t* getHeader( std::size_t id );
    group_header_t* getGroupHeader();

protected:
    Stream( std::string name );
    Stream( std::string name, int a_timeoutMs );
    Stream( std::string name, uint32_t images, uint32_t width, uint32_t height, uint32_t bpp, uint32_t a_buffers );
    bool setSize( std::size_t id, uint32_t size );
    char* getHeaderAddressFromElement( char* element, std::size_t id );
    char* getHeaderAddress( std::size_t id );
    elem_t m_element;
    DataBuffer* m_buffer;
private:
    group_header_t* getGroupHeaderFromElement( char* element );
};
}
#endif // SEPIA_STREAM_H
