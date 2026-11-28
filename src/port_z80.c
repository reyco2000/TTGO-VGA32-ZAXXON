/* builds port/z80.c with its hot functions in IRAM */
#include "esp_attr.h"
#define ZX_HOT IRAM_ATTR
#include "../port/z80.c"
