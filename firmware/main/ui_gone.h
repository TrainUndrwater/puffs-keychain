// A closed app's objects are deleted (nav.c apps_free): what pointed at them is cleared by its freed(), so everything finds
// "not built yet" again, as before the first open. tests/host/test_app_free.py checks that no object pointer is left out.
#pragma once
#include <string.h>
#define GONE(x) memset(&(x), 0, sizeof(x))
