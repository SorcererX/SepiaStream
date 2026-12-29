#include <sepia/reader.h>
#include <sepia/writer.h>

#include <cerrno>
#include <cstring>
#include <iostream>
#include <string>
#include <system_error>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
bool rejected( const std::string& name, unsigned width )
{
    try
    {
        sepia::Writer other( name, 1, width, 1, 8 );
    }
    catch( const std::system_error& error )
    {
        return error.code().value() == EWOULDBLOCK;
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
    const std::string name = "/sepia-writer-test-" + std::to_string( getpid() );
    {
        sepia::Writer writer( name, 1, 8, 1, 8 );
        sepia::Reader reader( name, 1000 );
        if( !reader.isOpen() || !childRejected( name ) || !rejected( name, 8 ) )
        {
            std::cerr << "Expected one writer and an independent reader" << std::endl;
            writer.setRemoveOnExit( true );
            return 1;
        }

        char frame[8] = "sample";
        writer.copyWrite( 0, frame );
        writer.update();
        if( !reader.latest( 1000 ) || memcmp( reader.getAddress( 0 ), frame, sizeof( frame ) ) != 0 )
        {
            std::cerr << "The original stream no longer delivers frames" << std::endl;
            writer.setRemoveOnExit( true );
            return 1;
        }
    }

    // Keep and reuse the buffer, then replace it with a different size.
    {
        sepia::Writer restarted( name, 1, 8, 1, 8 );
    }
    {
        sepia::Writer resized( name, 1, 32, 1, 8 );
        resized.setRemoveOnExit( true );
        if( resized.getSize( 0 ) != 32 || !rejected( name, 8 ) )
        {
            return 1;
        }
    }
    sepia::Reader removed( name, 0 );
    return removed.isOpen() ? 1 : 0;
}
