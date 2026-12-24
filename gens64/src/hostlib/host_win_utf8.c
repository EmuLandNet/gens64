/* gens64: file names in UTF-8 on Windows for gens-fltk (24.12).
   FLTK gives UTF-8 names (file choosers, drag and drop, the command line); the core, the archives
   (minizip, libchdr, mp3, ...) open files with fopen and the other ANSI functions of the C runtime. The
   manifest's activeCodePage UTF-8 makes those take UTF-8 only from Windows 10 1903 on: on Windows 7 a
   folder or file with Cyrillic letters was not found.
   The linker sends every call of these functions here (-Wl,--wrap=fopen ..., fltk.cmake): a name with
   bytes over 127 that is valid UTF-8 is opened through the wide-character function; any other name
   (plain ASCII, or ANSI text that is not UTF-8) goes to the original function as before. */
#ifdef _WIN32
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <io.h>
#include <direct.h>
#include <wchar.h>
#include <sys/stat.h>

/* bytes over 127 and valid UTF-8: the name is converted (else the A function as before) */
int Host_Utf8_Wide(const char *s)
{
	const unsigned char *p = (const unsigned char *) s;
	int high = 0;
	if (!p)
		return 0;
	while (*p)
	{
		unsigned c = *p, n, i;
		if (c < 0x80)
		{
			p++;
			continue;
		}
		high = 1;
		if (c >= 0xC2 && c <= 0xDF)
			n = 1;
		else if (c >= 0xE0 && c <= 0xEF)
			n = 2;
		else if (c >= 0xF0 && c <= 0xF4)
			n = 3;
		else
			return 0;
		for (i = 1; i <= n; i++)
			if ((p[i] & 0xC0) != 0x80)
				return 0;
		p += n + 1;
	}
	return high;
}

/* the name as wide characters (malloc'ed; NULL: no memory) */
wchar_t *Host_Utf8_To_Wide(const char *s)
{
	int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
	wchar_t *w;
	if (n <= 0)
		return NULL;
	w = (wchar_t *) malloc(n * sizeof(wchar_t));
	if (w)
		MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
	return w;
}

/* wide characters to UTF-8 in out (size bytes); 0 if it does not fit */
int Host_Wide_To_Utf8(const wchar_t *w, char *out, int size)
{
	int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, size, NULL, NULL);
	if (n <= 0 && size > 0)
		out[0] = 0;
	return n > 0;
}

FILE *__real_fopen(const char *name, const char *mode);
FILE *__wrap_fopen(const char *name, const char *mode)
{
	wchar_t *w, *m;
	FILE *f;
	if (!Host_Utf8_Wide(name))
		return __real_fopen(name, mode);
	w = Host_Utf8_To_Wide(name);
	m = Host_Utf8_To_Wide(mode);
	f = w && m ? _wfopen(w, m) : NULL;
	free(w);
	free(m);
	return f;
}

FILE *__real_freopen(const char *name, const char *mode, FILE *stream);
FILE *__wrap_freopen(const char *name, const char *mode, FILE *stream)
{
	wchar_t *w, *m;
	FILE *f;
	if (!Host_Utf8_Wide(name))
		return __real_freopen(name, mode, stream);
	w = Host_Utf8_To_Wide(name);
	m = Host_Utf8_To_Wide(mode);
	f = w && m ? _wfreopen(w, m, stream) : NULL;
	free(w);
	free(m);
	return f;
}

/* the functions with one name: the wide one when the name is UTF-8 */
#define WRAP1(ret, fn, wfn, fail) \
	ret __real_##fn(const char *name); \
	ret __wrap_##fn(const char *name) \
	{ \
		wchar_t *w; \
		ret r; \
		if (!Host_Utf8_Wide(name)) \
			return __real_##fn(name); \
		w = Host_Utf8_To_Wide(name); \
		r = w ? wfn(w) : (fail); \
		free(w); \
		return r; \
	}
/* (only the names the code calls: GENS_UTF8_WRAP in fltk.cmake) */
WRAP1(int, remove, _wremove, -1)
WRAP1(int, unlink, _wunlink, -1)
WRAP1(int, _mkdir, _wmkdir, -1)
WRAP1(int, _rmdir, _wrmdir, -1)
WRAP1(int, _chdir, _wchdir, -1)

int __real__access(const char *name, int mode);
int __wrap__access(const char *name, int mode)
{
	wchar_t *w;
	int r;
	if (!Host_Utf8_Wide(name))
		return __real__access(name, mode);
	w = Host_Utf8_To_Wide(name);
	r = w ? _waccess(w, mode) : -1;
	free(w);
	return r;
}
int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to)
{
	wchar_t *a, *b;
	int r;
	if (!Host_Utf8_Wide(from) && !Host_Utf8_Wide(to))
		return __real_rename(from, to);
	a = Host_Utf8_To_Wide(from);
	b = Host_Utf8_To_Wide(to);
	r = a && b ? _wrename(a, b) : -1;
	free(a);
	free(b);
	return r;
}

/* stat: struct stat of mingw-w64 (64-bit time, 32-bit size) is struct _stat64i32 */
_Static_assert(sizeof(struct stat) == sizeof(struct _stat64i32), "struct stat");
int __real_stat(const char *name, struct stat *st);
int __wrap_stat(const char *name, struct stat *st)
{
	wchar_t *w;
	int r;
	if (!Host_Utf8_Wide(name))
		return __real_stat(name, st);
	w = Host_Utf8_To_Wide(name);
	r = w ? _wstat64i32(w, (struct _stat64i32 *) st) : -1;
	free(w);
	return r;
}
#endif
