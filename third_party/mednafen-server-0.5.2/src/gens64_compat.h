/* gens64: what mednafen-server needs from the system, on Windows (Winsock) and POSIX. */
#ifndef GENS64_MEDNAFEN_SERVER_COMPAT_H
#define GENS64_MEDNAFEN_SERVER_COMPAT_H

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600	/* inet_ntop */
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <assert.h>
typedef SOCKET ms_socket_t;
/* Winsock takes char * buffers and option values */
#define setsockopt(a, b, c, d, e) setsockopt(a, b, c, (const char *) (d), e)
#define recv(a, b, c, d) recv(a, (char *) (b), (int) (c), d)
#define send(a, b, c, d) send(a, (const char *) (b), (int) (c), d)
#define ms_close_socket(s) closesocket(s)
#define MS_WOULD_BLOCK() (WSAGetLastError() == WSAEWOULDBLOCK || WSAGetLastError() == WSAEINTR)
#define MS_SOCK_ERRNO WSAGetLastError()
static inline void ms_nonblock(ms_socket_t s)
{
	u_long nb = 1;
	ioctlsocket(s, FIONBIO, &nb);
}
static inline int strncasecmp_(const char *a, const char *b, size_t n) { return _strnicmp(a, b, n); }
#define strncasecmp strncasecmp_
#else
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
typedef int ms_socket_t;
#define ms_close_socket(s) close(s)
#define MS_WOULD_BLOCK() (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
#define MS_SOCK_ERRNO errno
static inline void ms_nonblock(ms_socket_t s)
{
	fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
}
#endif

#endif
