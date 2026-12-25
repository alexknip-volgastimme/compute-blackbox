// SPDX-License-Identifier: GPL-3.0-or-later
// Host replay only. Include the implementation from the selected revision.
#include "transpose.c"

void render(int st, int attack, int mode, const int32_t *x, int32_t *y, int n, int *lags)
{
    Transpose live={0};
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={12+st,attack,12,100,100,mode};
    for (int t=0; t<n; t+=8) {
        int32_t b[16];
        for (int i=0; i<8; ++i) b[2*i]=b[2*i+1]=x[t+i];
        llfx_process(&live,p,b,8);
        for (int i=0; i<8; ++i) y[t+i]=b[2*i];
    }
    if (!lags) return;
    // Replay to each fork. Compare its silent branch with the cached
    // uninterrupted render, including overlapping 80 ms observation windows.
    Transpose replay={0};
    for (int t=0; t<n-3840; t+=8) {
        if (t>=4800 && t%960==0) {
            Transpose silent=replay;
            int j=0;
            for (; j<3840; j+=8) {
                int32_t z[16]={0};
                llfx_process(&silent,p,z,8);
                int i=0;
                while (i<8 && __builtin_abs(z[2*i]-y[t+j+i])<=167772) ++i;
                if (i<8) { j+=i; break; }
            }
            *lags++=j;
        }
        int32_t b[16];
        for (int i=0; i<8; ++i) b[2*i]=b[2*i+1]=x[t+i];
        llfx_process(&replay,p,b,8);
    }
}
