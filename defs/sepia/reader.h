#ifndef SEPIA_READER_H
#define SEPIA_READER_H
#include <sepia/stream.h>

namespace sepia
{
class Reader : public Stream
{
public:
    // Waits until the stream exists and for its next frame.
    Reader( const std::string& a_name );
    // Opens the stream if it exists within a_timeoutMs (negative: waits forever), without waiting for a frame:
    // check isOpen(), then take a frame with update( timeout ) or latest( timeout ).
    Reader( const std::string& a_name, int a_timeoutMs );
    ~Reader();
    Reader( const Reader& ) = delete;
    Reader& operator=( const Reader& ) = delete;

    bool isOpen() const;
    // The writer has removed the stream, or replaced it with one of another shape: nothing more comes in it. Open
    // the stream again for the new one.
    bool isRemoved() const;
    // Releases the frame held and waits for the next one.
    void update();
    // As update(), but gives up after a_timeoutMs (negative: waits forever). On false no frame is held,
    // and getAddress()/getHeader() return NULL.
    bool update( int a_timeoutMs );
    // Releases the frame held and takes the newest published one; if none is published yet, waits up to
    // a_timeoutMs for the next. The frame may be one already read: compare its frame_number.
    bool latest( int a_timeoutMs );
    // The newest frame newer than a_newerThan (a getSequence() value), waiting up to a_timeoutMs for one: unlike
    // latest( a_timeoutMs ) it does not return the same frame again when no new one comes.
    bool latest( int a_timeoutMs, uint64_t a_newerThan );
    // Releases the frame held, so the writer can reuse it.
    void release();
};
}

#endif // SEPIA_READER_H
