#ifndef SEPIA_SEMAPHORE_H
#define SEPIA_SEMAPHORE_H
#include <cstdlib>

namespace sepia {

class Semaphore
{
public:
    Semaphore( key_t key, int count );
    Semaphore( int shmid );
    void postAll( int number );
    void waitAll( int number );
    // Takes all counts if they are all free, without waiting; false if a reader holds one.
    bool tryWaitAll( int number );
    void post( int number );
    void wait( int number );
    // Takes one count, waiting up to a_timeoutMs (negative: forever). False on timeout or error.
    bool timedWait( int number, int a_timeoutMs );
    int getVal( int number );
    void setVal( int number, int value );
    // Removes the semaphore set from the system.
    void remove();
private:
    int m_count;
    int m_semid;
};

} // namespace sepia

#endif // SEPIA_SEMAPHORE_H
