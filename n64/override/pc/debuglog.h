/* The console version of src/pc/debuglog.h: logging compiles to nothing (no clock, no console UI). */
#pragma once
#include <stdio.h>
#include "pc/network/network.h"
#define LOG_DEBUG(...) ((void)0)
#define LOG_INFO(...) ((void)0)
#define LOG_ERROR(...) ((void)0)
#define LOG_CONSOLE(...) {}
