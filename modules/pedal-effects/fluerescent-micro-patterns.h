// SPDX-License-Identifier: GPL-3.0-only

// Two bits per voice, from kick in the least significant bits to crash.
#define BD(v) ((v) << 0)
#define SD(v) ((v) << 2)
#define PC(v) ((v) << 4)
#define LT(v) ((v) << 6)
#define HT(v) ((v) << 8)
#define CH(v) ((v) << 10)
#define OH(v) ((v) << 12)
#define CY(v) ((v) << 14)

.factory_hits = {
    // Straight
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(2) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    // Rock
    BD(3) | CH(2) | CY(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    BD(2) | CH(2), 0, BD(2) | CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    BD(2) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), HT(1), BD(2) | OH(2), HT(3),
    // Shuffle
    BD(3) | CH(3), 0, CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(2) | CH(3), 0, CH(1), SD(1),
    SD(3) | CH(2), 0, BD(1) | CH(1), 0,
    // Blues
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(1) | PC(1) | CH(1), 0,
    BD(2) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, PC(1) | CH(1), SD(1),
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(2) | CH(2), 0, CH(1), SD(1),
    SD(3) | CH(2), HT(1), BD(2) | OH(2), LT(2),
    // Disco
    BD(3) | CH(1), 0, OH(2), 0,
    BD(2) | SD(3) | CH(1), 0, OH(2), 0,
    BD(2) | CH(1), 0, OH(2), 0,
    BD(2) | SD(3) | CH(1), 0, OH(2), 0,
    // Funk
    BD(3) | CH(2), 0, PC(1) | CH(1), BD(1) | CH(1),
    SD(3) | CH(2), 0, BD(2) | CH(1), SD(1) | OH(1),
    BD(2) | CH(2), SD(1), PC(2) | CH(1), BD(2) | CH(1),
    SD(3) | CH(2), 0, CH(1), PC(1),
    // Breakbeat
    BD(3) | CH(2), 0, CH(1), CH(1),
    SD(3) | CH(2), 0, BD(2) | CH(2), 0,
    OH(2), 0, SD(3) | CH(1), BD(2) | CH(1),
    BD(2) | CH(2), 0, CH(1), SD(1),
    BD(3) | CH(2), 0, CH(1), BD(2) | PC(1) | CH(1),
    SD(3) | CH(2), 0, SD(1) | CH(2), 0,
    BD(2) | CH(2), 0, CH(1), SD(3),
    LT(2), 0, BD(2) | SD(1) | OH(2), CH(1),
    // Hip-Hop
    BD(3) | CH(2), 0, 0, CH(1),
    SD(3), 0, CH(1), BD(2),
    CH(2), 0, BD(2) | CH(1), 0,
    SD(3), 0, CH(1), CH(1),
    // Electro
    BD(3) | CH(2), 0, PC(2) | CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    BD(2) | CH(2), 0, PC(1) | CH(1), BD(2) | CH(1),
    SD(3) | CH(2), 0, OH(2), PC(2),
    // Motorik
    BD(3) | CH(2), CH(1), CH(2), CH(1),
    BD(2) | SD(3) | CH(2), CH(1), CH(2), CH(1),
    BD(2) | CH(2), CH(1), CH(2), CH(1),
    BD(2) | SD(3) | CH(2), CH(1), CH(2), CH(1),
    // Minimal
    BD(3), 0, CH(1), 0,
    0, 0, PC(1) | CH(1), 0,
    BD(2), 0, CH(1), 0,
    SD(2), 0, CH(1), PC(1),
    // Reggae
    CH(2), 0, CH(1), 0,
    CH(2), 0, PC(1) | CH(1), 0,
    BD(3) | SD(2) | CH(2), 0, CH(1), 0,
    CH(2), 0, PC(2) | CH(1), 0,
    // Dub
    CH(1), 0, 0, 0,
    CH(1), 0, PC(1) | OH(1), 0,
    BD(3) | SD(2) | CH(1), 0, 0, 0,
    0, 0, BD(2) | PC(2), 0,
    BD(2) | CH(1), 0, 0, 0,
    CH(1), 0, PC(1), 0,
    BD(3) | SD(2), 0, OH(1), 0,
    0, 0, LT(2), 0,
    // Bossa
    BD(3) | PC(2) | CH(1), 0, CH(2), 0,
    CH(1), 0, BD(2) | PC(2) | CH(2), 0,
    BD(3) | CH(1), 0, CH(2), 0,
    PC(2) | CH(1), 0, BD(2) | CH(2), 0,
    BD(3) | CH(1), 0, CH(2), 0,
    PC(2) | CH(1), 0, BD(2) | CH(2), 0,
    BD(3) | CH(1), 0, PC(2) | CH(2), 0,
    CH(1), 0, BD(2) | CH(2), 0,
    // Samba
    BD(3) | CH(1), CH(1), PC(2) | CH(2), BD(1) | CH(1),
    BD(2) | LT(1) | CH(1), PC(1) | CH(1), CH(2), BD(1) | SD(2) | CH(1),
    BD(3) | CH(1), CH(1), PC(2) | CH(2), BD(1) | HT(1) | CH(1),
    BD(2) | LT(2) | CH(1), PC(1) | CH(1), CH(2), BD(1) | SD(2) | CH(1),
    // Waltz 3/4
    BD(3) | CH(1), 0, CH(1), 0,
    SD(2) | CH(2), 0, CH(1), 0,
    SD(2) | CH(2), 0, CH(1), 0,
    // Blues 6/8
    BD(3) | CH(2), 0, CH(1), 0,
    CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(1) | CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    BD(1) | CH(1), 0,
    SD(3) | CH(2), 0, HT(1) | CH(1), 0,
    LT(2) | OH(1), 0,
    // Folk 6/8
    BD(3) | CH(2), 0, PC(2), 0,
    SD(1) | CH(1), 0,
    BD(2) | CH(2), 0, SD(1) | CH(1), 0,
    PC(2), 0,
    // Odd 5/4
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    SD(2) | CH(2), 0, PC(1) | CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    SD(2) | CH(2), 0, CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, HT(1) | OH(2), LT(2),
    // Odd 7/8
    BD(3) | CH(2), 0, CH(1), 0,
    BD(2) | SD(3) | CH(2), 0, PC(1) | CH(1), 0,
    BD(3) | CH(2), 0, PC(1) | CH(1), 0,
    SD(2) | CH(1), 0,
},
#undef BD
#undef SD
#undef PC
#undef LT
#undef HT
#undef CH
#undef OH
#undef CY

.factory_patterns = {
    {0, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Straight
    {16, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Rock
    {48, {4, 4, 1, 1, 16, {4, 4, 4, 4}}}, // Shuffle
    {64, {4, 4, 2, 1, 16, {4, 4, 4, 4}}}, // Blues
    {96, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Disco
    {112, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Funk
    {128, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Breakbeat
    {160, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Hip-Hop
    {176, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Electro
    {192, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Motorik
    {208, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Minimal
    {224, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Reggae
    {240, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Dub
    {272, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Bossa
    {304, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Samba
    {320, {3, 4, 1, 0, 12, {4, 4, 4}}}, // Waltz 3/4
    {332, {6, 8, 2, 0, 12, {6, 6}}}, // Blues 6/8
    {356, {6, 8, 1, 0, 12, {6, 6}}}, // Folk 6/8
    {368, {5, 4, 2, 0, 20, {12, 8}}}, // Odd 5/4
    {408, {7, 8, 1, 0, 14, {4, 4, 6}}}, // Odd 7/8
},
