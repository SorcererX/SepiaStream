#ifndef SEPIA_UTIL_PROGARGS_H
#define SEPIA_UTIL_PROGARGS_H
#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <typeinfo>

namespace sepia
{
namespace util
{

class ProgArgs
{
public:
    static void init( int argc, char** argv );
    static bool contains( const std::string& a_string );
    static const std::string value( const std::string& a_string, bool* a_valid = NULL );
    template <typename T> static T value( const std::string& a_string, bool* a_valid = NULL );

    static void addOptionDefaults( const std::string& a_option, const std::string& a_description );
    template <typename T> static void addOptionDefaults( const std::string& a_option, T* a_value, const std::string& a_description );
    static void printHelp();

protected:
    static void addDefault( const std::string& a_option, const std::string& a_value, const std::string& a_description );

private:
    ProgArgs() = delete;
    static std::map< std::string, std::string > sm_LongArgs;
    static std::map< std::string, std::pair< std::string, std::string> > sm_defaults;
};


template <typename T> T ProgArgs::value( const std::string& a_string, bool* a_valid )
{
    const std::string val = value( a_string, a_valid );

    // Chosen when compiled: a type without a conversion here does not compile (it used to return nothing).
    if constexpr( std::is_same_v< T, bool > )
    {
        // 1 or true (as the default is written, std::to_string gives 1 or 0).
        return val == "1" || val == "true";
    }
    else if constexpr( std::is_same_v< T, int > )
    {
        return std::stoi( val );
    }
    else if constexpr( std::is_same_v< T, float > )
    {
        return std::stof( val );
    }
    else if constexpr( std::is_same_v< T, double > )
    {
        return std::stod( val );
    }
    else if constexpr( std::is_same_v< T, long > )
    {
        return std::stol( val );
    }
    else if constexpr( std::is_same_v< T, long long > )
    {
        return std::stoll( val );
    }
    else if constexpr( std::is_same_v< T, long double > )
    {
        return std::stold( val );
    }
    else
    {
        static_assert( sizeof( T ) == 0, "ProgArgs::value: no conversion to this type" );
    }
}

template<typename T> inline void ProgArgs::addOptionDefaults( const std::string& a_option,
                                                        T* a_value,
                                                        const std::string& a_description )
{
    addDefault( a_option, std::to_string( *a_value ), a_description );

    if( contains( a_option ) )
    {
        bool valid = false;
        T tmpval = value<T>( a_option, &valid );
        if( valid )
        {
            *a_value = tmpval;
        }
    }
}

template<> inline void ProgArgs::addOptionDefaults< std::string >( const std::string& a_option,
                                              std::string* a_value,
                                              const std::string& a_description )
{
    addDefault( a_option, *a_value, a_description );

    if( contains( a_option ) )
    {
        bool valid = false;
        std::string tmpval = value( a_option, &valid );

        if( valid )
        {
            *a_value = tmpval;
        }
    }
}

}
}

#endif // SEPIA_UTIL_PROGARGS_H
