// gens64: UTF-8 file names on Windows (host_win_utf8.c, 24.12)
#ifndef HOST_WIN_UTF8_H
#define HOST_WIN_UTF8_H
#ifdef _WIN32
#include <wchar.h>
#ifdef __cplusplus
extern "C" {
#endif
int Host_Utf8_Wide(const char *s);			// bytes over 127, valid UTF-8
wchar_t *Host_Utf8_To_Wide(const char *s);		// malloc'ed
int Host_Wide_To_Utf8(const wchar_t *w, char *out, int size);
#ifdef __cplusplus
}
#endif
#endif
#endif
