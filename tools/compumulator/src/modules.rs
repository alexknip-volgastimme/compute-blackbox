// SPDX-License-Identifier: GPL-3.0-only
use super::{Machine, Result, Value, RAM_BASE};
use serde_json::json;
use std::fs;

pub struct Modules(Vec<(String, Vec<u8>)>);

impl Modules {
    pub fn new(job: &Value) -> Result<Self> {
        let mut files = Vec::new();
        for m in job["modules"].as_array().ok_or("module list")? {
            files.push((
                m["name"].as_str().ok_or("module name")?.to_owned(),
                fs::read(m["file"].as_str().ok_or("module file")?)?,
            ));
        }
        Ok(Self(files))
    }

    pub fn ranges(&self, machine: &Machine) -> Vec<Value> {
        // Search the executable arena. The transfer buffer elsewhere in RAM
        // can contain a complete LLFX that has never been staged for execution.
        let ram: Vec<_> = (0x5e000..0x74000)
            .map(|i| machine.soc.ram.read8(i))
            .collect();
        let mut found = Vec::new();
        for (offset, _) in ram.windows(4).enumerate().filter(|(_, w)| *w == b"LLFX") {
            let Some(header) = ram.get(offset..offset + 68) else {
                continue;
            };
            let word = |i| u32::from_le_bytes(header[i..i + 4].try_into().unwrap());
            let half = |i| u16::from_le_bytes([header[i], header[i + 1]]) as usize;
            let size = word(8) as usize;
            if size < 68 || size > 65534 {
                continue;
            }
            let Some(image) = ram.get(offset..offset + size) else {
                continue;
            };
            let code = half(28);
            let mut payload = if header[6] == 4 {
                (68u64 + 24 * header[32] as u64 + word(64) as u64 + 15) & !15
            } else {
                64 + 16 * header[32] as u64
            };
            // SPL1 and SPL2 put their descriptor before the code and constants after it.
            if matches!(header[35], 2 | 3) {
                payload += 16;
            }
            if code == 0 || half(30) >= code || payload + code as u64 + 4 > size as u64 {
                continue;
            }
            let crc = u32::from_le_bytes(image[size - 4..].try_into().unwrap());
            let matched = self.0.iter().find(|(_, bytes)| bytes == image);
            if matched.is_none() && checksum(&image[..size - 4]) != crc {
                continue;
            }
            let name = matched.map(|(n, _)| n.clone()).unwrap_or_else(|| {
                let end = header[40..60].iter().position(|&b| b == 0).unwrap_or(20);
                format!(
                    "{}@{:08x}",
                    String::from_utf8_lossy(&header[40..40 + end]),
                    crc
                )
            });
            let base = RAM_BASE + 0x5e000 + offset as u32;
            found.push(json!({"file":name,"image_address":base,"crc32":crc,
                "address":base+payload as u32,"code_bytes":code,"image_bytes":size,
                "state_bytes_per_instance":half(26) | (half(38)<<16)}));
        }
        found
    }
}

fn checksum(bytes: &[u8]) -> u32 {
    let mut c = u32::MAX;
    for &b in bytes {
        c ^= u32::from(b);
        for _ in 0..8 {
            c = (c >> 1) ^ (0xedb88320 & 0u32.wrapping_sub(c & 1));
        }
    }
    !c
}
