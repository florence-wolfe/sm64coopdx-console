#include <stdio.h>
#include "version.h"
#include "types.h"

static char sVersionString[MAX_VERSION_LENGTH] = { 0 };

#ifdef TARGET_N64 // and the console's release (n64/Makefile's N64_RELEASE): a console joins one of its own
#define N64_TEXT(x) #x
#define N64_RELEASE_TEXT(x) N64_TEXT(x)
#endif

const char* get_version(void) {
    snprintf(
        sVersionString, MAX_VERSION_LENGTH,
#if defined(TARGET_N64)
        "%s console v%s", SM64COOPDX_VERSION, N64_RELEASE_TEXT(N64_RELEASE)
#elif defined(VERSION_US)
        "%s", SM64COOPDX_VERSION
#else
        "%s %s", SM64COOPDX_VERSION, VERSION_REGION
#endif // VERSION_US
    );
    return sVersionString;
}

#ifdef COMPILE_TIME
const char* get_version_with_build_date(void) {
    snprintf(
        sVersionString, MAX_VERSION_LENGTH,
#if defined(VERSION_US)
        "%s, %s", SM64COOPDX_VERSION, COMPILE_TIME
#else
        "%s %s, %s", SM64COOPDX_VERSION, VERSION_REGION, COMPILE_TIME
#endif // VERSION_US
    );
    return sVersionString;
}
#endif