/* Where each of an object's common fields is in its rawData (include/object_fields.h), for an index that's no constant */
#include "types.h"
#include "object_fields.h"

#define P(i) OBJECT_FIELD_AT(i)
#define P8(i) P(i), P(i + 1), P(i + 2), P(i + 3), P(i + 4), P(i + 5), P(i + 6), P(i + 7)
const u8 gN64ObjectFieldPlaces[0x50] = { P8(0x00), P8(0x08), P8(0x10), P8(0x18), P8(0x20), P8(0x28), P8(0x30), P8(0x38), P8(0x40), P8(0x48) };
