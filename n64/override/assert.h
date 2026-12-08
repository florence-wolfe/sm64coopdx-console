/* The console has no assert: coopdx's checks compile to nothing, as in a release build. */
#pragma once
#define assert(expr) ((void)0)
#define static_assert _Static_assert
