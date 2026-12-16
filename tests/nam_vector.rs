// SPDX-License-Identifier: GPL-3.0-only
// Compile against COMPUMULATOR's pinned fm1-soc hwdsp.rs. Host-only lower
// bound, deliberately outside the guaranteed operand widths of the SDK.
#[allow(dead_code)]
#[path = "hwdsp.rs"]
mod hd;
use hd::{HwDsp, Mem, BASE, VEC_ACC};

struct Ram(Vec<u32>);
impl Mem for Ram {
    fn rd(&mut self, a: u32) -> u32 {
        self.0[a as usize / 4]
    }
    fn wr(&mut self, a: u32, v: u32) {
        self.0[a as usize / 4] = v;
    }
}

fn main() {
    let image = std::fs::read(std::env::args().nth(1).unwrap()).unwrap();
    let code = u16::from_le_bytes([image[28], image[29]]) as usize;
    let start = image.len() - code - 4;
    let weights: Vec<u32> = image[start..start + 7488]
        .chunks_exact(4)
        .map(|w| u32::from_le_bytes(w.try_into().unwrap()))
        .collect();
    let mut ram = Ram(vec![0; 1024]);
    let mut hw = HwDsp::default();
    let mut seed = 277u32;
    // The packed LLFX order is [mix,bias,tap0.c0,...]. One descriptor
    // per output, X advances by a gathered frame, Y stays, Z interleaves.
    let mut offset = 3;
    let mut total = 0;
    for layer in 0..24 {
        let n = match layer {
            14 | 15 => 47,
            23 => 50,
            _ => 20,
        };
        let rows = if layer == 23 { 1 } else { 3 };
        let (x, y, z) = (32, 512, 768);
        for r in 0..rows {
            let desc = [
                1 | VEC_ACC | (2 << 6) | (2 << 8) | (2 << 10),
                (4 * x) as u32,
                (4 * (y + n * r)) as u32,
                (4 * (z + r)) as u32,
                (24 << 24) | (8 << 12) | n as u32,
                ((4 * rows) << 20) as u32 | (4 * n) as u32,
                0,
                0,
            ];
            ram.0[r * 8..r * 8 + 8].copy_from_slice(&desc);
        }
        ram.0[y..y + n * rows].copy_from_slice(&weights[offset..offset + n * rows]);
        offset += rows * n + if rows == 3 { 12 } else { 0 };
        let mut diff = 0;
        let mut peak = 0;
        let mut time = 0;
        for _ in 0..64 {
            for i in 0..8 * n {
                seed = seed.wrapping_mul(1664525).wrapping_add(1013904223);
                ram.0[x + i] = if i % n == 1 {
                    1 << 20
                } else {
                    ((seed as i32) >> 11) as u32
                };
            }
            hw.write(&mut ram, BASE + 4, 0, 0);
            hw.write(&mut ram, BASE, 0x49 | ((rows as u32) << 8), 0);
            time = (0..10000).find(|t| hw.read(BASE, *t) & 128 != 0).unwrap();
            for f in 0..8 {
                for r in 0..rows {
                    let acc = (0..n).fold(0i64, |a, j| {
                        a.wrapping_add(
                            ram.0[x + f * n + j] as i32 as i64 * ram.0[y + r * n + j] as i32 as i64,
                        )
                    });
                    let target = (acc >> 24) as i32;
                    let actual = ram.0[z + f * rows + r] as i32;
                    let rounded = ((acc as i128).abs() + (1 << 23)) >> 24;
                    assert_eq!(
                        actual,
                        (rounded * acc.signum() as i128).clamp(i32::MIN as i128, i32::MAX as i128)
                            as i32
                    );
                    diff += usize::from(actual != target);
                    peak = peak.max(actual.abs_diff(target));
                }
            }
        }
        total += time;
        println!(
            "{layer:2}  n={n} rows={rows} busy={time} different={diff}/{} peak={peak}",
            512 * rows
        );
    }
    assert_eq!(offset, 1871);
    // Reuse the one-row head descriptor. Probe signed saturation and the
    // half-away rounding rule at both signs, outside the DI probe range.
    ram.0[32..768].fill(0);
    ram.0[512] = 1 << 30;
    ram.0[513] = 1 << 23;
    for frame in 0..8 {
        let sign: i32 = if frame % 2 == 0 { 1 } else { -1 };
        let base = 32 + 50 * frame;
        if frame < 4 {
            ram.0[base] = (sign * (1 << 30)) as u32;
        } else {
            ram.0[base + 1] = sign as u32;
        }
    }
    hw.write(&mut ram, BASE + 4, 0, 0);
    hw.write(&mut ram, BASE, 0x49 | (1 << 8), 0);
    assert!((0..10000).any(|t| hw.read(BASE, t) & 128 != 0));
    for (f, &z) in ram.0[768..776].iter().enumerate() {
        let expected = match (f < 4, f % 2) {
            (true, 0) => i32::MAX,
            (true, _) => i32::MIN,
            (false, 0) => 1,
            (false, _) => -1,
        };
        assert_eq!(z as i32, expected);
    }
    println!("total busy per quantum {total}");
}
