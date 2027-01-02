#include <sepia/reader.h>
#include <sepia/sharedmemory.h>
#include <sepia/writer.h>

#include <cstring>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#if defined( _WIN32 )
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

static_assert( !std::is_copy_constructible_v< sepia::Writer > );
static_assert( !std::is_copy_assignable_v< sepia::Writer > );

namespace
{
// With the SEP3 headers these frame sizes keep each info_t aligned.
constexpr unsigned frameWidth = 12;
constexpr unsigned resizedWidth = 36;

bool rejected( const std::string& name, unsigned width )
{
    try
    {
        sepia::Writer other( name, 1, width, 1, 8 );
    }
    catch( const std::runtime_error& error )
    {
        return std::strstr( error.what(), "already has a writer" ) != nullptr;
    }
    return false;
}

bool childRejected( const char* program, const std::string& name )
{
#if defined( _WIN32 )
    return _spawnl( _P_WAIT, program, "single_writer", name.c_str(), nullptr ) == 0;
#else
    const pid_t pid = fork();
    if( pid == 0 )
    {
        execlp( program, program, name.c_str(), static_cast<char*>( nullptr ) );
        _exit( 1 );
    }
    int status = 0;
    return pid > 0 && waitpid( pid, &status, 0 ) == pid && WIFEXITED( status ) && WEXITSTATUS( status ) == 0;
#endif
}
}

int main( int argc, char* argv[] )
{
    if( argc == 2 )
    {
        return rejected( argv[1], frameWidth ) && rejected( argv[1], resizedWidth ) ? 0 : 1;
    }

#if defined( _WIN32 )
    const int pid = _getpid();
#else
    const pid_t pid = getpid();
#endif
    std::string name = "/sepia-writer-" + std::to_string( pid );
    try
    {
        std::optional< sepia::Writer > writer( std::in_place, name, 1, frameWidth, 1, 8 );
        std::optional< sepia::Reader > reader( std::in_place, name, 1000 );
        if( !reader->isOpen() || !childRejected( argv[0], name ) || !rejected( name, frameWidth ) )
        {
            throw std::runtime_error( "Expected one writer and an independent reader" );
        }

        // The process and reader stay alive while the writer gives up the stream.
        writer.reset();
        if( reader->isRemoved() )
        {
            throw std::runtime_error( "Releasing the writer removed the stream" );
        }
        writer.emplace( name, 1, frameWidth, 1, 8 );
        char frame[frameWidth] = "sample";
        writer->copyWrite( 0, frame );
        writer->update();
        if( !reader->latest( 1000 ) || std::memcmp( reader->getAddress( 0 ), frame, sizeof( frame ) ) != 0 )
        {
            throw std::runtime_error( "The reader did not receive the restarted writer's frame" );
        }

        // On Windows the old mapping keeps its name until the last reader closes it.
        reader.reset();
        writer.emplace( name, 1, resizedWidth, 1, 8 );
        writer->setRemoveOnExit( true );
        if( writer->getSize( 0 ) != resizedWidth || !rejected( name, frameWidth ) )
        {
            throw std::runtime_error( "Expected the resized stream to have one writer" );
        }
        reader.emplace( name, 1000 );
        writer.reset();
        if( !reader->isRemoved() )
        {
            throw std::runtime_error( "Reader did not see the stream removal" );
        }
        reader.reset();
        sepia::Reader removed( name, 0 );
        if( removed.isOpen() )
        {
            throw std::runtime_error( "Stream still exists after removal" );
        }
    }
    catch( const std::exception& error )
    {
        std::cerr << error.what() << std::endl;
        sepia::SharedMemory::close( name );
        return 1;
    }
}
