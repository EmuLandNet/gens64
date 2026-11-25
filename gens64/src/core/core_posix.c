/* gens64: the functions of the MSVC C runtime that the C files of the core call, for systems without
   them (Linux; linux.cmake). The C++ files get them as macros from core_compat.h. */
#include <ctype.h>
#include <strings.h>

int stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }

char *_strupr(char *s)
{
	char *p;
	for (p = s; *p; p++) *p = (char) toupper((unsigned char) *p);
	return s;
}
