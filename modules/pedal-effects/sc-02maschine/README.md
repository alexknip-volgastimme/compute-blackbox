# STIMMASCHINE (SC-02, alpha)

SC-02/SSI-263A vowel tract with the existing STIMMASCHINE external carrier and articulation.
33 vowel targets in the native phone naming/order, plus RANDOM; not a full speech-chip emulator.
Four variable formant centres and fixed F5. Centres are acoustic frequency approximations, quantized to 25 Hz, using the STIMMVERK SV02 acoustic tuning law. The original STIMMASCHINE bandwidths, resonance processing, attack and AUTO TALK, SLEW, formant shift/LFO, Q, DEGRADE, MIX and VOLUME controls are retained. No ROM image, raw ROM rows, or consonant synthesis is included.
AUTO TALK SLEW defaults to 0 (fastest, stepped transition); 100 spans the full half-cycle. Module ID 0x53433032 is retained from SC-02MASCHINE. The legacy STIMMASCHINE (0x53544d56) is archived separately and is not an automatic preset migration target.

State: 300 bytes; latency declaration: 0 frames. Real pedal DMA admission remains to be tested.
