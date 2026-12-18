/* gens64: mednafen-server run inside the emulator (a thread of gens-fltk), Windows and POSIX.
   Built with GENS64_EMBED; without it the files build the standalone server as before.
   See ../README.gens64.md. */
#ifndef GENS64_MEDNAFEN_SERVER_EMBED_H
#define GENS64_MEDNAFEN_SERVER_EMBED_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mednafen_server_config
{
	int port;			/* 4046 */
	int max_clients;		/* 16 */
	const char *password;		/* NULL / "": none */
	int connect_timeout;		/* seconds (login) */
	int idle_timeout;		/* seconds */
	volatile int *stop;		/* set to 1 to end the server */
	void (*log)(void *user, const char *line);	/* what the server prints (may be NULL) */
	void *log_user;
	volatile int *listening;	/* set to 1 when it listens (NULL: not wanted) */
} mednafen_server_config;

/* Runs the server until *stop; returns 0, or -1 if it could not start (the reason went to log). */
int mednafen_server_run(const mednafen_server_config *cfg);

#ifdef __cplusplus
}
#endif

#endif
