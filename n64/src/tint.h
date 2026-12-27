/* The world's colors as Lua has set them (n64/src/tint.c). */
#pragma once
#include <stdbool.h>

bool n64_tint_begin(void); /* the world's drawing starts: FALSE: no mod has set any */
void n64_tint_end(void);   /* and is over */
void n64_tint_forget(void); /* Lua's closed: none's set */
