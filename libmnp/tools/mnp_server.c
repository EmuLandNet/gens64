/* libmnp - runs the embedded mednafen-server (third_party/mednafen-server-0.5.2, GPL-2.0-or-later)
   for SECONDS seconds, the way gens-fltk runs it in a thread: mnp_server PORT SECONDS [PASSWORD] */
#include "gens64_embed.h"

#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
static void sleep_s(int s) { Sleep(s * 1000); }
#else
#include <pthread.h>
#include <unistd.h>
static void sleep_s(int s) { sleep(s); }
#endif

static volatile int stop_flag, listening;
static mednafen_server_config cfg;
static int result;

static void log_line(void *u, const char *line)
{
	(void) u;
	printf("[server] %s\n", line);
	fflush(stdout);
}

#ifdef _WIN32
static DWORD WINAPI run(LPVOID p) { (void) p; result = mednafen_server_run(&cfg); return 0; }
#else
static void *run(void *p) { (void) p; result = mednafen_server_run(&cfg); return NULL; }
#endif

int main(int argc, char **argv)
{
	if (argc < 3)
	{
		fprintf(stderr, "mnp_server PORT SECONDS [PASSWORD]\n");
		return 2;
	}
	cfg.port = atoi(argv[1]);
	cfg.max_clients = 16;
	cfg.password = argc > 3 ? argv[3] : NULL;
	cfg.stop = &stop_flag;
	cfg.listening = &listening;
	cfg.log = log_line;
	for (int round = 0; round < 2; round++)	/* twice: the server starts again in the same process */
	{
		stop_flag = listening = 0;
#ifdef _WIN32
		HANDLE t = CreateThread(NULL, 0, run, NULL, 0, NULL);
#else
		pthread_t t;
		pthread_create(&t, NULL, run, NULL);
#endif
		sleep_s(round ? 1 : atoi(argv[2]));
		printf("listening: %d\n", listening);
		stop_flag = 1;
#ifdef _WIN32
		WaitForSingleObject(t, INFINITE);
#else
		pthread_join(t, NULL);
#endif
		printf("server returned %d\n", result);
	}
	return 0;
}
