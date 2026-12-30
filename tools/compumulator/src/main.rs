// SPDX-License-Identifier: GPL-3.0-only
use fm1_core::Bus;
use fm1_soc::{
    machine::{Machine, Options},
    stock_from_package, Board, RAM_BASE, XIP_BASE,
};
use serde_json::{json, Value};
use std::{collections::BTreeMap, error::Error, fs, io::Write};

mod modules;

type Result<T> = std::result::Result<T, Box<dyn Error>>;
type Watches = BTreeMap<String, Vec<u32>>;

// For a simulated warm reset carry a single complete GraphTiming record,
// from its key through the final budget field. Use the guest's DWARF layout.
fn history_size(watches: &Watches) -> Result<u32> {
    let budget = watches.get("observing.budget").ok_or("missing DMA budget")?;
    Ok(budget[2] + budget[1])
}

fn snapshot(m: &mut Machine, watches: &Watches) -> BTreeMap<String, u32> {
    watches
        .iter()
        .filter_map(|(name, spec)| {
            let mut addr = spec[0];
            let size = spec[1];
            if let Some(offset) = spec.get(2) {
                let ptr = m.soc.read32(addr);
                if ptr < RAM_BASE || ptr >= RAM_BASE + m.soc.ram.len() as u32 {
                    return None;
                }
                addr = ptr + offset;
            }
            let value = match size {
                1 => m.soc.read8(addr) as u32,
                2 => m.soc.read16(addr) as u32,
                _ => m.soc.read32(addr),
            };
            Some((name.clone(), value))
        })
        .collect()
}

fn run(m: &mut Machine, n: u32, trace: &mut Option<std::io::BufWriter<fs::File>>) -> Result<()> {
    let result = m.run(n);
    if let (Some(events), Some(file)) = (&mut m.soc.flash.events, trace) {
        for e in events.drain(..) {
            writeln!(file, "{}", json!({"op":e.kind, "address":e.address, "requested":e.requested,
                "completed":e.completed, "operation":e.cut_index}))?;
        }
    }
    if m.soc.flash.cut() {
        return Err("power cut during NOR mutation".into());
    }
    result?;
    if m.soc.resets != 0 {
        return Err("firmware reset during test".into());
    }
    if let Some(fault) = &m.soc.periph.blackbox.dma_fault {
        return Err(fault.clone().into());
    }
    if let Some(fault) = &m.soc.cpu1_fault {
        return Err(fault.clone().into());
    }
    Ok(())
}

fn apply(m: &mut Machine, event: &Value) -> Result<()> {
    let b = &mut m.soc.periph.blackbox;
    if let Some(gpio) = event["gpio"].as_array() {
        let port = gpio[0].as_u64().ok_or("GPIO port")? as usize;
        let mask = gpio[1].as_u64().ok_or("GPIO mask")? as u32;
        let pins = b.gpio_down.get_mut(port).ok_or("GPIO outside board")?;
        if gpio[2] == true {
            *pins |= mask;
        } else {
            *pins &= !mask;
        }
    } else if let Some(value) = event["encoder_pins"].as_u64() {
        b.gpio_down[2] = (!value as u32) & 3;
    } else if let Some(adc) = event["adc"].as_array() {
        m.soc.periph.adc_value[adc[0].as_u64().ok_or("ADC channel")? as usize] =
            adc[1].as_u64().ok_or("ADC value")? as u16;
    } else if let Some(bytes) = event["midi"].as_array() {
        let msg = bytes
            .iter()
            .map(|v| {
                v.as_u64()
                    .and_then(|n| u8::try_from(n).ok())
                    .ok_or("invalid MIDI byte")
            })
            .collect::<std::result::Result<Vec<_>, _>>()?;
        m.soc.usb.midi_send(&msg);
    }
    Ok(())
}

// Factory firmware uses its own clock and USB stack. Drive the real guest
// from the web client's SysEx requests, independently of COMPUTE's 48 kHz
// capture contract. Each line is one complete request or response.
fn stock_probe(m: &mut Machine, path: &str, job: &Value) -> Result<()> {
    use std::io::BufRead;
    let service = job["ram_service"].as_str();
    if let Some(binary) = service {
        // Model the SPL handoff to a separately linked RAM service.
        // Never patch the guest app, SPL or physical flash to enter it.
        let code = fs::read(binary)?;
        if code.is_empty() || code.len() > 0x14000 {
            return Err("invalid OTA RAM image size".into());
        }
        m.cpu.pc = 0x01c0a800;
        for (i, b) in code.iter().enumerate() {
            m.soc.write8(m.cpu.pc + i as u32, *b);
        }
    }
    m.soc.usb_plug();
    while m.soc.periph.ms() < if service.is_some() { 250 } else { 1500 } {
        run(m, 4096, &mut None)?;
    }
    let b = &m.soc.periph.blackbox;
    println!("{}", json!({"product": m.soc.usb.product(), "rate": b.rate,
        "blocks": b.blocks, "amp": b.amp, "irq": b.irq_count, "dma": b.last_words/2}));
    for line in std::io::stdin().lock().lines() {
        let request: Vec<u8> = serde_json::from_str(&line?)?;
        m.soc.usb.midi_take();
        m.soc.usb.midi_send(&request);
        let deadline = m.soc.periph.ms() + 1800;
        loop {
            run(m, 4096, &mut None)?;
            // fm1_core_reset latches PWR_CON. The emulator does not execute
            // the ROM or SPL on that write. Capture the handoff explicitly.
            if job["update_probe"] == true && m.soc.read32(0x10000) & 16 != 0 {
                if let Some(lcd) = job["update_lcd"].as_str() {
                    fm1_soc::write_bmp(lcd, &m.soc.lcd.fb, m.soc.lcd.inverted)?;
                }
                fs::write(path, &m.soc.flash.mem)?;
                println!("{}", json!({"reset_requested":true}));
                return Ok(());
            }
            if let Some(reply) = m.soc.usb.midi_take().iter().find(|msg| msg.first() == Some(&0xf0)) {
                println!("{}", serde_json::to_string(reply)?);
                break;
            }
            if m.soc.periph.ms() >= deadline {
                return Err("stock MIDI timeout".into());
            }
        }
    }
    fs::write(path, &m.soc.flash.mem)?;
    Ok(())
}

fn main_run() -> Result<()> {
    let path = std::env::args().nth(1).ok_or("expected a prepared job")?;
    let j: Value = serde_json::from_slice(&fs::read(path)?)?;
    let strict = j["mode"] == "strict";
    let opts = Options {
        strict,
        sfc: true,
        ram_size: 512 * 1024,
        mhz: 360, // fixed wall timebase; the guest controls PLL2
        jit: !strict,
        skip_idle: !strict,
        lcd_timed: strict,
        ..Default::default()
    };
    let mut stock =
        stock_from_package(&fs::read(j["firmware"].as_str().ok_or("firmware")?)?, None)?;
    if stock.board != Board::BlackBox {
        return Err("expected BlackBox firmware".into());
    }
    let lib6 = matches!(stock.identity.as_str(), "BlackBox_976" | "BlackBox_977");
    let expanded = matches!(stock.identity.as_str(), "BlackBox_974" | "BlackBox_975");
    let unified = expanded || stock.identity == "BlackBox_973";
    let base = if lib6 { 0x54000 } else if unified { 0x48000 } else { 0x40000 };
    if let Some(file) = j["fixture"].as_str() {
        if stock.app_end > base {
            return Err("firmware has no M6 library partition".into());
        }
        let data = fs::read(file)?;
        if (data.len() == 0xa9000) != lib6 || (data.len() == 0xb5000) != expanded || (data.len() == 0xb3000) != (unified && !expanded) {
            return Err("wrong library layout".into());
        }
        stock
            .flash
            .get_mut(base..base + data.len())
            .ok_or("fixture size")?
            .copy_from_slice(&data);
    }
    let physical = j["flash_in"].as_str().map(fs::read).transpose()?;
    if let Some(image) = &physical {
        if image.len() != stock.flash.len() || image.len() != 1 << 20 {
            return Err("expected exactly 1 MiB of physical SPI NOR".into());
        }
        // The package supplies the SPL handoff and SFC window. Check its head
        // and encrypted app directory before attributing execution to this build.
        let lo = fm1_soc::XIP_FLASH_OFFSET;
        if image[lo..lo+0x120] != stock.flash[lo..lo+0x120]
            || (image[..lo] != stock.flash[..lo] && j["verified_spl"] != true) {
            return Err("unverified physical SPL or app directory differs from selected FWSC".into());
        }
        // Real units keep their own SPL and isd_config when an app is installed.
        // Build boot parameters from that physical head before restoring XIP.
        stock.flash[..lo].copy_from_slice(&image[..lo]);
    }
    let entry = stock.entry;
    let mut m = Machine::from_stock(stock, &opts);
    let timing = std::env::var("COMPUMULATOR_PI32").unwrap_or_default();
    if !timing.is_empty() {
        if !strict || !matches!(timing.as_str(), "phase" | "probe") {
            return Err("COMPUMULATOR_PI32 requires strict mode and phase or probe".into());
        }
        let ticks = std::env::var("COMPUMULATOR_ALNK_TICKS").unwrap_or_else(|_| "80".into()).parse::<i32>()?;
        if ticks.unsigned_abs() >= 2000 {
            return Err("ALNK phase must be less than half the DMA8 period".into());
        }
        m.soc.periph.alnk_phase = ticks;
    }
    if let Some(image) = physical {
        m.soc.restore_flash(&image);
    }
    // Change the 9F reply only. Timing, protection and page behavior remain
    // those of the simulated NOR, not measured properties of another part.
    if let Some(id) = j["nor_jedec"].as_u64() {
        if id > 0xffffff { return Err("invalid JEDEC ID".into()); }
        m.soc.flash.jedec = [(id >> 16) as u8, (id >> 8) as u8, id as u8];
    }
    if let Some(path) = j["elf_image"].as_str() {
        let image = fs::read(path)?;
        let start = (entry - XIP_BASE) as usize;
        if m.soc.xip.get(start..start + image.len()) != Some(&image) {
            return Err("ELF load segments do not match the installed NOR app".into());
        }
    }
    let mut flash_trace = j["flash_trace"].as_str().map(fs::File::create).transpose()?.map(std::io::BufWriter::new);
    if flash_trace.is_some() { m.soc.flash.events = Some(Vec::new()); }

    m.soc.periph.adc_value[2] = 512;
    m.soc.periph.adc_value[9] = 1023;
    if let Some(path) = j["stock_probe"].as_str() {
        return stock_probe(&mut m, path, &j);
    }
    let usb_rate = j["usb_rate"].as_u64().unwrap_or(48000);
    if !matches!(usb_rate, 44100 | 48000) {
        return Err("unsupported USB sample rate".into());
    }
    m.soc.usb.playback_want = (j["usb_playback"] == true).then_some(usb_rate as u32);
    let attach_ms = j["usb_attach_ms"].as_u64().unwrap_or(0);
    // A DAW can open OUT independently after the host negotiates IN.
    // Keep the rate during enumeration so the host selects the right endpoint.
    let playback_open = j["usb_playback_open_ms"].as_u64().unwrap_or(0);
    let mut plugged = attach_ms == 0;
    if plugged { m.soc.usb_plug(); }
    if j["usb_capture"] == true {
        m.soc.usb.audio_record(usb_rate as u32);
    }
    let watches: Watches = serde_json::from_value(j["watch"].clone())?;
    if j["stale_dma_history"] == true {
        let last = watches.get("timings.last_used").ok_or("missing DMA history")?;
        m.soc.write8(last[0], 0xa5);
    } else if j["stale_dma_history"].is_array() {
        let row: Vec<u8> = serde_json::from_value(j["stale_dma_history"].clone())?;
        let last = watches.get("timings.last_used").ok_or("missing DMA history")?;
        let used = watches.get("observing.used").ok_or("missing DMA used flag")?;
        if row.len() != history_size(&watches)? as usize {
            return Err("wrong GraphTiming record size".into());
        }
        for (i, byte) in row.into_iter().enumerate() {
            m.soc.write8(last[0] - used[2] + i as u32, byte);
        }
    }
    let dma = j["dma"].as_u64().unwrap_or(0);
    let mut failure = None;
    let boot = (|| -> Result<()> {
        let warm = j["warmup_ms"].as_u64().ok_or("warmup_ms")?;
        loop {
            run(&mut m, 4096, &mut flash_trace)?;
            if !plugged && m.soc.periph.ms() >= attach_ms {
                m.soc.usb_plug();
                plugged = true;
            }
            if playback_open != 0 && j["usb_playback"] == true && m.soc.usb.product().is_some() {
                m.soc.usb.playback_want =
                    (m.soc.periph.ms() >= playback_open).then_some(usb_rate as u32);
            }
            let p = &m.soc.periph;
            if p.ms() >= warm
                && p.blackbox.amp
                && p.blackbox.rate == 48000
                && (dma == 0 || p.blackbox.last_words as u64 == 2 * dma)
                && (!j["needs_usb"].as_bool().unwrap_or(false) || m.soc.usb.product().is_some())
            {
                break;
            }
            if p.ms() > warm + 3000 {
                return Err("boot timeout waiting for amp, USB and requested DMA at 48 kHz".into());
            }
        }
        // A wall-clock boot can differ by one block across firmware builds.
        // Match the exact number of silent frames processed by slot 0 for LFO parity.
        let target = j["slot0_warmup_frames"].as_u64().unwrap_or(0);
        // SPL and bypassed instances can leave the slot counter at zero.
        let transfers = j["dma_warmup_transfers"].as_u64().unwrap_or(0);
        if transfers != 0 && target != 0 {
            return Err("select one warmup counter".into());
        }
        let (target, name, rate) = if transfers != 0 {
            let counter = match m.soc.periph.blackbox.last_words / 2 {
                8 => "dma6.transfers",
                16 => "dma5.transfers",
                _ => return Err("DMA warmup requires 8 or 16 frames".into()),
            };
            (transfers, counter, 1)
        } else {
            (target, "slot0.budget_frames", 48)
        };
        if target != 0 {
            let spec = watches.get(name).ok_or("counter warmup requires ELF")?;
            let counter = BTreeMap::from([(name.to_owned(), spec.clone())]);
            let deadline = m.soc.periph.ms() + target / rate + 100;
            loop {
                let current = *snapshot(&mut m, &counter).get(name).ok_or("missing warmup counter")? as u64;
                if current == target { break; }
                if current > target || m.soc.periph.ms() > deadline {
                    return Err("unreachable warmup count".into());
                }
                run(&mut m, 211, &mut flash_trace)?;
            }
        }
        // Arm immediately after a DMA boundary. The next RX half starts the DI.
        let blocks = m.soc.periph.blackbox.blocks;
        let timeout = m.soc.periph.ms() + 10;
        while m.soc.periph.blackbox.blocks == blocks {
            run(&mut m, 211, &mut flash_trace)?;
            if m.soc.periph.ms() > timeout {
                return Err("DMA stopped before capture".into());
            }
        }
        Ok(())
    })();
    if let Err(e) = boot {
        failure = Some(e.to_string());
    }
    let modules = modules::Modules::new(&j)?;
    let ranges = modules.ranges(&m);
    let mut current_ranges = ranges.clone();
    let mut epochs = Vec::new();
    let mut epoch_start = 0;
    let mut next_scan = 0;
    let images = watches
        .iter()
        .filter(|(k, _)| k.ends_with(".image") || k.ends_with(".crc"))
        .map(|(k, v)| (k.clone(), v.clone()))
        .collect();
    let mut live = snapshot(&mut m, &images);
    let before = snapshot(&mut m, &watches);
    let start_ms = m.soc.periph.ms();
    let usb_packets = m.soc.usb.audio_packets;
    let usb_underruns = m.soc.usb.audio_underruns;
    let usb_out = m.soc.usb.playback_packets;
    let usb_lost = m.soc.usb.playback_lost;
    let counter_start_tick = m.soc.periph.cycles;
    m.soc.usb.audio.clear();
    let b = &mut m.soc.periph.blackbox;
    let capture_clock = b.clock.mhz();
    let start_tick = b.boundary;
    let (blocks, irq, over, late, c1_run, irq_ticks) = (
        b.blocks,
        b.irq_count,
        b.overruns,
        b.late,
        b.core1_ticks_run,
        b.irq_time,
    );
    let masked = b.masked_overruns;
    b.irq_peak = 0;
    b.min_slack = None;
    let input = fs::read(j["pcm"].as_str().ok_or("input PCM")?)?;
    b.input = input
        .chunks_exact(4)
        .map(|s| i32::from_le_bytes(s.try_into().unwrap()))
        .collect();
    if j["usb_playback"] == true {
        // The guitar fixture is always 48 kHz. Feed the host the same DI at
        // its negotiated sample rate, independently of the device ASRC.
        let frames = b.input.len() / 2;
        for i in 0..frames as u64 * usb_rate / 48000 {
            let at = (i * 48000 / usb_rate) as usize;
            let frac = (i * 48000 % usb_rate) as i64;
            for ch in 0..2 {
                let a = b.input[2 * at + ch] as i64;
                let b = b.input[2 * (at + 1).min(frames - 1) + ch] as i64;
                let sample = a + (b - a) * frac / usb_rate as i64;
                m.soc.usb.playback_pcm.push_back((sample >> 8) as i16);
            }
        }
        if j["reamp"] == true {
            b.input.clear();
        }
    }
    b.record = true;
    let frames = j["frames"].as_u64().ok_or("frames")?;
    let hz = m.soc.periph.hz;
    let events = j["events"].as_array().ok_or("events")?;
    let mut ei = 0;
    let mut trace = fs::File::create("blocks.jsonl")?;
    let mut history = Vec::new();
    let mut midi_received = Vec::new();
    let mut midi_frames = Vec::new();
    let mut voice_changes = Vec::new();
    let voice_watch = watches.get("midi_voice_pending");
    let mut last_pending = 0;
    let mut pc0 = BTreeMap::<u32, u64>::new();
    let mut last_block = blocks;
    let counters = watches
        .iter()
        .filter(|(k, _)| {
            k.ends_with(".faults")
                || k.ends_with(".misses")
                || k.ends_with(".count")
                || k.ends_with(".rejected")
                || k.ends_with(".overruns")
                || k.ends_with(".underruns")
        })
        .map(|(k, v)| (k.clone(), v.clone()))
        .collect();
    let mut last_counts = snapshot(&mut m, &counters);
    let mut irq_pc = 0;
    let mut hot_irq = BTreeMap::<u32, u64>::new();
    let mut c1_total = BTreeMap::<u32, u64>::new();
    let stacks: Vec<(u32, u32, String)> = serde_json::from_value(j["stacks"].clone())?;
    let mut stack_use = BTreeMap::<String, u32>::new();
    let mut samples = 0u32;
    let instructions = [
        m.cpu.insn_count,
        m.cpu1.as_ref().map_or(0, |c| c.insn_count),
    ];
    // TX-first writes the output before RX completes this block.
    while failure.is_none() && (m.soc.periph.blackbox.output.len() < frames as usize * 2
        || m.soc.periph.alnk_second != u64::MAX) {
        let now = m.soc.periph.cycles;
        let frame = (now - start_tick) * 48000 / hz;
        if frame > frames + 4800 {
            failure = Some("DMA stopped during capture".into());
            break;
        }
        while ei < events.len() && events[ei]["frame"].as_u64().ok_or("event frame")? <= frame {
            let event = &events[ei];
            if let Some(mask) = event["dma_veto"].as_u64() {
                // Poison only the exact graph the guest has just published.
                let base = m.soc.read32(watches.get("observing").ok_or("no graph")?[0]);
                if base < RAM_BASE || base >= RAM_BASE + m.soc.ram.len() as u32 {
                    return Err("no active DMA history".into());
                }
                for name in ["fault_mask", "budget", "probe_failed", "qualified"] {
                    let spec = watches.get(&format!("observing.{name}")).ok_or("missing GraphTiming field")?;
                    let value = if name == "qualified" { 0 } else { mask as u32 };
                    match spec[1] {
                        1 => m.soc.write8(base + spec[2], value as u8),
                        4 => m.soc.write32(base + spec[2], value),
                        _ => return Err("unexpected GraphTiming field size".into()),
                    }
                }
                let record: Vec<u8> = (0..history_size(&watches)?)
                    .map(|i| m.soc.read8(base + i)).collect();
                history.push(json!({"frame":frame,"event":event,"state":snapshot(&mut m,&watches),
                                    "history_record":record}));
            } else if event.get("check").is_some() {
                history
                    .push(json!({"frame":frame,"event":event,"state":snapshot(&mut m,&watches)}));
            } else {
                apply(&mut m, event)?;
                history.push(json!({"frame":frame,"event":event}));
            }
            ei += 1;
        }
        let pc = m.cpu.pc;
        let in_audio_irq = m.soc.periph.blackbox.irq_start.is_some();
        if in_audio_irq {
            irq_pc = pc;
        }
        for (lo, hi, name) in &stacks {
            for sp in [m.cpu.sp, m.cpu1.as_ref().map_or(0, |c| c.sp)] {
                if (*lo..=*hi).contains(&sp) {
                    let peak = stack_use.entry(name.clone()).or_default();
                    *peak = (*peak).max(hi - sp);
                }
            }
        }
        // Vary the deterministic sample interval so it does not lock to a DMA period.
        if let Err(e) = run(&mut m, 97 + samples % 157, &mut flash_trace) {
            failure = Some(e.to_string());
            break;
        }
        let observed_frame = (m.soc.periph.cycles - start_tick) * 48000 / hz;
        for message in m.soc.usb.midi_take() {
            midi_received.push(message);
            midi_frames.push(observed_frame);
        }
        if let Some(address) = voice_watch {
            let pending = m.soc.read32(address[0]);
            if pending != last_pending {
                voice_changes.push((observed_frame, pending));
                last_pending = pending;
            }
        }
        samples = samples.wrapping_add(53);
        let weight = m.soc.periph.cycles - now;
        *pc0.entry(pc).or_default() += weight;
        if in_audio_irq {
            *hot_irq.entry(pc).or_default() += weight;
        }
        if m.soc.periph.blackbox.blocks != last_block {
            let counts = snapshot(&mut m, &counters);
            let changes: BTreeMap<_, _> = counts
                .iter()
                .filter(|(k, v)| last_counts.get(*k) != Some(*v))
                .map(|(k, v)| (k.clone(), *v))
                .collect();
            last_counts = counts;
            let b = &mut m.soc.periph.blackbox;
            let hottest =
                |hist: &BTreeMap<u32, u64>| hist.iter().max_by_key(|(_, v)| *v).map(|(pc, _)| *pc);
            let cpu1_hot = hottest(&b.core1_profile);
            for (pc, ticks) in std::mem::take(&mut b.core1_profile) {
                *c1_total.entry(pc).or_default() += ticks;
            }
            let end = b.output.len() / 2;
            writeln!(
                trace,
                "{}",
                json!({"end":end,"frames":b.last_words/2,"amp":b.amp,"rate":b.rate,
                "irq_pc_sample":irq_pc,"cpu0_irq_hot_pc":hottest(&hot_irq),"cpu1_hot_pc":cpu1_hot,
                "previous_irq_ticks":b.last_irq_ticks,"previous_irq_slack_ticks":b.last_slack,"cpu0_pc":m.cpu.pc,"cpu1_pc":m.cpu1.as_ref().map(|c|c.pc),
                "overwritten":b.overruns-over,"masked":b.masked_overruns-masked,"late":b.late-late,"counter_changes":changes})
            )?;
            hot_irq.clear();
            irq_pc = 0;
            last_block = b.blocks;
            let graph = snapshot(&mut m, &images);
            if graph != live || (images.is_empty() && end >= next_scan) {
                live = graph;
                next_scan = end + 2048;
                let observed = modules.ranges(&m);
                if observed != current_ranges {
                    epochs.push(
                        json!({"start":epoch_start,"end":end,"ranges":current_ranges,
                        "ticks":[std::mem::take(&mut pc0),std::mem::take(&mut c1_total)]}),
                    );
                    current_ranges = observed;
                    epoch_start = end;
                }
            }
            if m.soc.periph.blackbox.rate != 48000 {
                failure = Some("codec clock changed during 48 kHz capture".into());
            }
        }
    }
    let after = snapshot(&mut m, &watches);
    let end_tick = m.soc.periph.cycles;
    let b = &m.soc.periph.blackbox;
    let scale = 1e6 / hz as f64;
    let span = end_tick.saturating_sub(counter_start_tick).max(1) as f64;
    let pcm: Vec<u8> = b
        .output
        .iter()
        .take(2 * frames as usize)
        .flat_map(|s| s.to_le_bytes())
        .collect();
    fs::write("output.pcm", &pcm)?;
    fm1_soc::write_bmp("lcd.bmp", &m.soc.lcd.fb, m.soc.lcd.inverted)?;
    if j["usb_capture"] == true {
        fs::write(
            "usb.pcm",
            m.soc
                .usb
                .audio
                .iter()
                .flat_map(|s| s.to_le_bytes())
                .collect::<Vec<_>>(),
        )?;
    }
    if let Some(trace) = &mut flash_trace { trace.flush()?; }
    if let Some(path) = j["flash_out"].as_str() { fs::write(path, &m.soc.flash.mem)?; }
    if let Some(path) = j["save_nor"].as_str() {
        let end = if lib6 || expanded { 0xfd000 } else if unified { 0xfb000 } else { 0xa3000 };
        fs::write(path, &m.soc.flash.mem[base..end])?;
    }
    epochs.push(json!({"start":epoch_start,"end":pcm.len()/8,"ranges":current_ranges,"ticks":[pc0,c1_total]}));
    let usb_report = json!({"product":m.soc.usb.product(),"midi_pending":m.soc.usb.midi_pending(),
        "out_packets":m.soc.usb.playback_packets-usb_out,"out_lost":m.soc.usb.playback_lost-usb_lost,
        "rate":m.soc.usb.audio_rate,"packets":m.soc.usb.audio_packets-usb_packets,
        "underruns":m.soc.usb.audio_underruns-usb_underruns,"midi_received":midi_received,"midi_frames":midi_frames,"voice_pending_changes":voice_changes});
    let report = json!({"failure":failure,"boot_ms":start_ms,"mode":j["mode"],"clock_mhz":b.clock.mhz(),"capture_clock_mhz":capture_clock,"pll2_transitions":b.clock.transitions,"capture_start_tick":start_tick,
        "pi32_timing":timing,"alnk_ticks":m.soc.periph.alnk_phase,
        "rate":b.rate,"last_dma_frames":b.last_words/2,"rx_address":b.adr[1],"tx_address":b.adr[0],
        "blocks":b.blocks-blocks,"irqs":b.irq_count-irq,"irq_peak_us":b.irq_peak as f64*scale,
        "minimum_slack_us":b.min_slack.map(|v|v as f64*scale),"late_blocks":b.late-late,
        "overwritten_blocks":b.overruns-over,"masked_blocks":b.masked_overruns-masked,"dma_gap_frames":b.gap_frames,
        "cpu0_irq_percent":100.0*(b.irq_time-irq_ticks) as f64/span,
        "cpu1_scheduled_percent":100.0*(b.core1_ticks_run-c1_run) as f64/span,
        "counter_start_tick":counter_start_tick,
        "instructions":[m.cpu.insn_count-instructions[0],m.cpu1.as_ref().map_or(0,|c|c.insn_count)-instructions[1]],
        "final_pc":[m.cpu.pc,m.cpu1.as_ref().map(|c|c.pc)],"ticks_per_second":hz,"capture_ticks":end_tick.saturating_sub(start_tick),
        "sampled_stack_peak_bytes":stack_use,"epochs":epochs,"module_ranges":ranges,"before":before,"after":after,
        "events":history,"usb":usb_report,"flash_ops":m.soc.flash.ops,"power_cut":m.soc.flash.cut()});
    fs::write("machine.json", serde_json::to_vec(&report)?)?;
    Ok(())
}

fn main() {
    if let Err(err) = main_run() {
        eprintln!("COMPUMULATOR: {err}");
        std::process::exit(2);
    }
}
