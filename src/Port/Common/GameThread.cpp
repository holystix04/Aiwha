#include "GameThread.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace {

constexpr unsigned StackBytes = 64 * 1024 * 1024;

struct FCall
{
    void (*Fn)(void*);
    void* Arg;
};

#if defined(_WIN32)
DWORD WINAPI Entry(void* Param)
#else
void* Entry(void* Param)
#endif
{
    FCall* Call = static_cast<FCall*>(Param);
    Call->Fn(Call->Arg);
    return 0;
}

}

bool port::RunOnGameThread(void (*fn)(void*), void* arg)
{
    FCall Call = {fn, arg};
#if defined(_WIN32)
    HANDLE Thread = CreateThread(nullptr, StackBytes, Entry, &Call, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!Thread)
        return false;
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    return true;
#else
    pthread_attr_t Attr;
    pthread_attr_init(&Attr);
    pthread_attr_setstacksize(&Attr, StackBytes);
    pthread_t Thread;
    const bool bStarted = pthread_create(&Thread, &Attr, Entry, &Call) == 0;
    pthread_attr_destroy(&Attr);
    return bStarted && pthread_join(Thread, nullptr) == 0;
#endif
}
