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
