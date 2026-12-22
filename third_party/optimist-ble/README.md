# Optimist BLE

The BLE C sources and WL82 HAL come from [w0ts/optimist](https://github.com/w0ts/optimist/tree/0aa4a2116330931edfe1be3dfe4077bbf44bbe97), revision `0aa4a2116330931edfe1be3dfe4077bbf44bbe97`. The source layout corresponds to upstream `firmware/src/ble` and `firmware/hal`. The BLE stack is the work of hdavid and the Optimist contributors. Optimist is copyright 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments, and the Optimist contributors.

The copied source files carry their original SPDX headers. COMPUTE uses the GPL-3.0-only option for dual-licensed files. The GPL text is at the repository root. The captured RF table retains its Apache-2.0 licence and attribution.

The COMPUTE board glue is in `firmware/ble` and `firmware/core/ble_service.h`. COMPUTE modifies the two WL82 HAL headers to stop the RF program on the first BBP, RF-SPI or opcode error. Black Box overrides T34 and samples the baseband end address. Driver hooks validate the baseband DMA descriptors before link start and count advertising and interrupt activity.

The [Felucca BSP calibration](https://github.com/hugelton/felucca-bsp/blob/033f8279df35af942973964fae01872be12759a1/chip/fm1_rf_cal.h) is Apache-2.0. See [the license](Apache-2.0.txt) and the original copyright notices in `hal/fm1_rf_cal.h`. COMPUTE adapts its scan, wait bounds and failure handling, merges unmeasured factory fields in RAM and uses the existing Optimist replay and VM reader. The captured input tables are unchanged. The build packs the replay for Flash and the radio expands it on the user stack before group 2. See [Bluetooth engineering notes](../../docs/M9-BLE.md).
