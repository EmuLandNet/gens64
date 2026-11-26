// gens64: threads and time for the emulation core (core_host.h: Core_Mutex_*, Core_Thread_Start_Low,
// Core_Sleep, Core_Time_Ms), shared by the programs other than Gens.exe (gens-movietest, gens-fltk).
// cdda_mp3.cpp decodes MP3 tracks ahead in a background thread.
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

#include "core_host.h"
#ifdef _WIN32
struct Core_Mutex { CRITICAL_SECTION cs; };

extern "C" Core_Mutex *Core_Mutex_Create(void)
{
	Core_Mutex *m = new Core_Mutex;
	InitializeCriticalSection(&m->cs);
	return m;
}

extern "C" void Core_Mutex_Destroy(Core_Mutex *m)
{
	DeleteCriticalSection(&m->cs);
	delete m;
}

extern "C" void Core_Mutex_Lock(Core_Mutex *m) { EnterCriticalSection(&m->cs); }
extern "C" void Core_Mutex_Unlock(Core_Mutex *m) { LeaveCriticalSection(&m->cs); }

struct Thread_Arg { void (*fn)(void *); void *arg; };

static DWORD WINAPI Thread_Main(LPVOID p)
{
	Thread_Arg a = *(Thread_Arg *) p;
	delete (Thread_Arg *) p;
	a.fn(a.arg);
	return 0;
}

extern "C" int Core_Thread_Start_Low(void (*fn)(void *), void *arg)
{
	Thread_Arg *a = new Thread_Arg;
	a->fn = fn;
	a->arg = arg;
	HANDLE h = CreateThread(NULL, 0, Thread_Main, a, 0, NULL);
	if (!h)
	{
		delete a;
		return 0;
	}
	SetThreadPriority(h, THREAD_PRIORITY_LOWEST);
	CloseHandle(h);
	return 1;
}

extern "C" void Core_Sleep(unsigned int ms) { Sleep(ms); }
extern "C" unsigned int Core_Time_Ms(void) { return GetTickCount(); }
#else
// POSIX threads (the MP3 preloading of cdda_mp3.cpp)
struct Core_Mutex { pthread_mutex_t m; };

extern "C" Core_Mutex *Core_Mutex_Create(void)
{
	Core_Mutex *m = new Core_Mutex;
	pthread_mutexattr_t a;
	pthread_mutexattr_init(&a);
	pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);	// as a CRITICAL_SECTION
	pthread_mutex_init(&m->m, &a);
	pthread_mutexattr_destroy(&a);
	return m;
}

extern "C" void Core_Mutex_Destroy(Core_Mutex *m)
{
	pthread_mutex_destroy(&m->m);
	delete m;
}

extern "C" void Core_Mutex_Lock(Core_Mutex *m) { pthread_mutex_lock(&m->m); }
extern "C" void Core_Mutex_Unlock(Core_Mutex *m) { pthread_mutex_unlock(&m->m); }

struct Thread_Arg { void (*fn)(void *); void *arg; };

static void *Thread_Main(void *p)
{
	Thread_Arg a = *(Thread_Arg *) p;
	delete (Thread_Arg *) p;
	a.fn(a.arg);
	return NULL;
}

extern "C" int Core_Thread_Start_Low(void (*fn)(void *), void *arg)
{
	Thread_Arg *a = new Thread_Arg;
	a->fn = fn;
	a->arg = arg;
	pthread_t t;
	if (pthread_create(&t, NULL, Thread_Main, a))
	{
		delete a;
		return 0;
	}
	pthread_detach(t);
	return 1;
}

extern "C" void Core_Sleep(unsigned int ms)
{
	struct timespec ts = { (time_t) (ms / 1000), (long) (ms % 1000) * 1000000L };
	nanosleep(&ts, NULL);
}

extern "C" unsigned int Core_Time_Ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned int) (ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}
#endif
