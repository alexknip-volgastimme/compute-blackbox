// SPDX-License-Identifier: GPL-3.0-only
// Run a position-independent LLFX containing embedded data and local calls.
// Only fetched instructions are decoded. No device peripherals are mapped.
use fm1_core::{Bus, Cpu};
use std::slice;

// Retain only the decoder cache, never registers or simulated state.
thread_local! {
    static DECODER: std::cell::RefCell<Cpu> = std::cell::RefCell::new(Cpu::new(0));
}
struct Ram(Vec<u8>);
impl Bus for Ram {
    fn read8(&mut self, a: u32) -> u8 { self.0[a as usize] }
    fn read16(&mut self, a: u32) -> u16 {
        u16::from_le_bytes(self.0[a as usize..][..2].try_into().unwrap())
    }
    fn read32(&mut self, a: u32) -> u32 {
        u32::from_le_bytes(self.0[a as usize..][..4].try_into().unwrap())
    }
    fn write8(&mut self, a: u32, v: u8) { self.0[a as usize] = v; }
    fn write16(&mut self, a: u32, v: u16) {
        self.0[a as usize..][..2].copy_from_slice(&v.to_le_bytes());
    }
    fn write32(&mut self, a: u32, v: u32) {
        self.0[a as usize..][..4].copy_from_slice(&v.to_le_bytes());
    }
}

// The Python fixture supplies exactly the declared state, 128 control bytes
// and two i32 channels per frame. The first page is reserved for the sentinel.
#[no_mangle]
pub unsafe extern "C" fn process(state: *mut u8, params: *const u8, pcm: *mut u8, frames: u32,
    fft: Option<unsafe extern "C" fn(*mut u8, u32) -> u32>) {
    let code = include_bytes!("text.bin");
    let state = slice::from_raw_parts_mut(state, STATE_BYTES);
    let params = slice::from_raw_parts(params, 128);
    let pcm = slice::from_raw_parts_mut(pcm, frames as usize * 8);
    let data = (4096 + code.len() + 15) & !15;
    let controls = (data + state.len() + 15) & !15;
    let audio = controls + params.len();
    let mut ram = Ram(vec![0; audio + pcm.len() + 4096]);
    ram.0[4096..][..code.len()].copy_from_slice(code);
    ram.0[data..][..state.len()].copy_from_slice(state);
    ram.0[controls..audio].copy_from_slice(params);
    ram.0[audio..][..pcm.len()].copy_from_slice(pcm);
    if fft.is_some() {
        // PI32 LLFX_WET_PORT_OFFSET = 44 + 32 + three 32-bit pointers.
        ram.write32(controls as u32 + 88, 16);
        ram.write32(16, 32); // envelope
        ram.write32(20, data as u32);
        ram.write32(24, 4); // callback sentinel
    }
    let mut cpu = Cpu::new(4096 + ENTRY);
    let swap_cache = |cpu: &mut Cpu| DECODER.with_borrow_mut(|cache| {
        std::mem::swap(&mut cpu.icache, &mut cache.icache);
        std::mem::swap(&mut cpu.icache_x, &mut cache.icache_x);
    });
    swap_cache(&mut cpu);
    cpu.regs[..4].copy_from_slice(&[data as u32, controls as u32, audio as u32, frames]);
    cpu.sp = ram.0.len() as u32;
    for _ in 0..1_000_000 {
        cpu.step(&mut ram).unwrap();
        if cpu.pc == 4 {
            assert_eq!(cpu.regs[0], data as u32);
            assert!(state.len() >= 2050 * 4);
            cpu.regs[0] = fft.unwrap()(ram.0[data..].as_mut_ptr(), cpu.regs[1]);
            cpu.pc = cpu.rets;
        }
        if cpu.pc == 0 {
            swap_cache(&mut cpu);
            state.copy_from_slice(&ram.0[data..][..state.len()]);
            pcm.copy_from_slice(&ram.0[audio..][..pcm.len()]);
            return;
        }
    }
    panic!("LLFX failed to return");
}
