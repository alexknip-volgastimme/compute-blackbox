# RITMIK AMP v6

The archived package is the exact LLFX from COMPUTE `ec792b6` before the DSP update. It uses module ID `0x5254414d`, ABI 1.4 and 272 bytes of state. SHA-256 `57b2334b6cf35dd0c46047c1126bb7a6aa904867d24316759a5f3d07123e6ba5`.

To rebuild it, check out that commit, install the JieLi toolchain pinned by that checkout and run `make ritmik-amp`. Compare `build/modules/pedal-effects/ritmik-amp.llfx` against the archived package. [Source and UI](https://github.com/alexknip-volgastimme/compute-blackbox/tree/ec792b6/modules/pedal-effects/ritmik-amp)
