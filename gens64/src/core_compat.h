/* gens64: force-included in the emulation core (gens_core) instead of msvc_compat.h: the same MSVC 2008
   environment (standard headers, min/max, svnrev.h) without windows.h. docs/core-split.md, stage 3. */
#pragma once
#ifdef __cplusplus
#include <algorithm>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <list>
#include <fstream>
#include <iostream>
#include <sstream>
#include <memory>
#include <limits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#endif
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifndef min
#define min(a,b) (((a) < (b)) ? (a) : (b))
#endif
#ifndef max
#define max(a,b) (((a) > (b)) ? (a) : (b))
#endif
#include "svnrev.h"
#define vscprintf _vscprintf

#ifndef _WIN32
/* the names of the MSVC C runtime that the core uses, on other systems */
#include <strings.h>
#include <unistd.h>
#define stricmp strcasecmp
#define _stricmp strcasecmp
#define strnicmp strncasecmp
#define _strnicmp strncasecmp
#define _snprintf snprintf
#define _unlink unlink
#define _getmaxstdio() 0
#ifdef __cplusplus
#include <cstdarg>
static inline int _vscprintf(const char *f, va_list a) { va_list c; va_copy(c, a); int n = vsnprintf(NULL, 0, f, c); va_end(c); return n; }
static inline char *itoa(int v, char *s, int radix) { if (radix == 16) sprintf(s, "%x", v); else sprintf(s, "%d", v); return s; }
#endif
#endif
