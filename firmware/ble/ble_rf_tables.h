// SPDX-License-Identifier: GPL-3.0-only
#include "ble_rf_tables_v15.h"
#include "packed_rf.h"

// Decode on the CPU0 user stack, before touching the front end. No permanent
// buffer, allocation, or decompression inside the timing-sensitive RF burst.
static int bt_unpack_rf(uint8_t *out)
{
    unsigned i=0, n=0;
    while (i<sizeof packed_rf) {
        unsigned tag=packed_rf[i++];
        unsigned count=tag<128 ? tag+1 : ((tag>>3)&15)+3;
        if (count>sizeof ble_rf_prog-n) return 0;
        if (tag<128) {
            if (count>sizeof packed_rf-i) return 0;
            while (count--) out[n++]=packed_rf[i++];
        } else {
            if (i==sizeof packed_rf) return 0;
            unsigned back=1+((tag&7)<<8)+packed_rf[i++];
            if (back>n) return 0;
            while (count--) { out[n]=out[n-back]; ++n; }
        }
    }
    return n==sizeof ble_rf_prog;
}
