#include <sepia/reader.h>
#include <sepia/writer.h>

#include <cstring>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static_assert( !std::is_copy_constructible_v< sepia::Writer > );
static_assert( !std::is_copy_assignable_v< sepia::Writer > );

namespace
{
bool rejected( const std::string& name, unsigned width )
{
    try
    {
        sepia::Writer other( name, 1, width, 1, 8 );
    }
    catch( const std::runtime_error& )
    {
        return true;
    }
    return false;
}

bool childRejected( const std::string& name )
{
    const pid_t pid = fork();
    if( pid == 0 )
    {
        _exit( rejected( name, 8 ) && rejected( name, 32 ) ? 0 : 1 );
    }
    int status = 0;
    return pid > 0 && waitpid( pid, &status, 0 ) == pid && WIFEXITED( status ) && WEXITSTATUS( status ) == 0;
}
}

int main()
{
    const std::string name = "/sepia-writer-" + std::to_string( getpid() );
    try
    {
        std::optional< sepia::Writer > writer( std::in_place, name, 1, 8, 1, 8 );
        sepia::Reader reader( name, 1000 );
        if( !reader.isOpen() || !childRejected( name ) || !rejected( name, 8 ) )
        {
            throw std::runtime_error( "Expected one writer and an independent reader" );
        }

        // The process and reader stay alive while the writer gives up the stream.
        writer.reset();
        writer.emplace( name, 1, 8, 1, 8 );
        char frame[8] = "sample";
        writer->copyWrite( 0, frame );
        writer->update();
        if( !reader.latest( 1000 ) || std::memcmp( reader.getAddress( 0 ), frame, sizeof( frame ) ) != 0 )
        {
            throw std::runtime_error( "The reader did not receive the restarted writer's frame" );
        }
        reader.release();
        writer.emplace( name, 1, 32, 1, 8 );
        writer->setRemoveOnExit( true );
        if( writer->getSize( 0 ) != 32 || !rejected( name, 8 ) )
        {
            throw std::runtime_error( "Expected the resized stream to have one writer" );
        }
        writer.reset();
        sepia::Reader removed( name, 0 );
        if( removed.isOpen() )
        {
            throw std::runtime_error( "Stream still exists after removal" );
        }
    }
    catch( const std::exception& error )
    {
        std::cerr << error.what() << std::endl;
        shm_unlink( name.c_str() );
        return 1;
    }
}
