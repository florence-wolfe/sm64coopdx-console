/* The console version of src/pc/debuglog.h: no clock or console UI. In N64_NETLOG=1 builds (n64/Makefile),
 * coopdx's log goes to the console's, for following the network's packets; otherwise nowhere (its errors
 * include vanilla's audio heap filling its pools, by design). */
#pragma once
#include <stdio.h>
#include "pc/network/network.h"
#define LOG_DEBUG(...) ((void)0)
#ifdef N64_NETLOG
#define LOG_INFO(fmt, ...) printf("coopdx: " fmt "\n", ##__VA_ARGS__)
#define LOG_ERROR(fmt, ...) printf("coopdx: error: " fmt "\n", ##__VA_ARGS__)
#else
#define LOG_INFO(...) ((void)0)
#define LOG_ERROR(...) ((void)0)
#endif
#define LOG_CONSOLE(...) {}
