#include <iostream>
#include <vector>
#include <chrono>
#include <cstring>
#include <thread>
#include <sepia/writer.h>

int main( int argc, char** argv )
{
    std::vector< char > image;
    image.resize( 1280 * 1024 );
    image.reserve( 1280 * 1024 );
    for( std::size_t i = 0; i < image.size(); i++ )
    {
        image[i] = i % 255;
    }
    sepia::Writer writer( "/image", 2, 1280, 1024, 8 );
    while( true )
    {
        std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
        std::cout << "." << std::flush;
        writer.copyWrite( 0, image.data() );
        writer.copyWrite( 1, image.data() );
        writer.update();
    }
}
