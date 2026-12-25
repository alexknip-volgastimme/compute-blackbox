"""Execute the pi32v2 integer and float32 subset used in M5 via the vendor disassembler.

The model takes only the bytes copied into executable SRAM and the entry offset.
Translate once per distinct text image. Reject unknown instructions.
"""
import ctypes
import os
from pathlib import Path
import re
import subprocess


class PcRelativeData(ValueError):
    """This entry reads its own code image and needs the instruction interpreter."""


def translate(code, entry, work, state_bytes=512, param_bytes=8, max_frames=16, count_instructions=False, raw_input=False, raw_input_offset=76):
    if entry >= 16 and code.startswith(b"LLFX-LATENCY-R0\x01"):
        code, entry = code[16:], entry-16
    tc = Path(os.environ.get("JIELI_TOOLCHAIN", Path.home()/".jieli/toolchain"))
    (work/"text.bin").write_bytes(code)
    (work/"text.S").write_text('.text\n.globl module\n.type module,@function\nmodule:\n'
                               '.incbin "text.bin"\n.size module, .-module\n')
    subprocess.run([tc/"pi32v2/bin/clang", "-target", "pi32v2", "-c", "text.S", "-o", "text.o"],
                   cwd=work, check=True)
    dis = subprocess.check_output([tc/"common/bin/objdump", "-d", "-mcpu=r3", "-mattr=+fprev1", "text.o"], cwd=work, text=True)
    params_at = (state_bytes + 15) & ~15
    pcm_at = params_at + 128
    raw_at = pcm_at + max_frames*8
    stack_end = raw_at + (max_frames*8 if raw_input else 0) + 1024
    save = f'memcpy(state,mem,{state_bytes}); memcpy(pcm,mem+{pcm_at//4},frames*8); return r0;'
    output = ['#include <stdint.h>', '#include <string.h>', '#include <stdlib.h>',
              'static float F(uint32_t u){float f;memcpy(&f,&u,4);return f;}',
              'static uint32_t U(float f){uint32_t u;memcpy(&u,&f,4);return u;}',
              'uint32_t process(void *state, const uint8_t *params, int32_t *pcm, unsigned frames) {',
              f'uint32_t mem[{stack_end//4}]={{0}}, sp={stack_end}, rets=UINT32_MAX, return_pc, tmp, tmp_hi, ' + ','.join(f'r{i}=0' for i in range(16)) + ';',
              f'memcpy(mem,state,{state_bytes}); memcpy(mem+{params_at//4},params,{param_bytes}); memcpy(mem+{pcm_at//4},pcm,frames*8);',
              f'r0=0; r1={params_at}; r2={pcm_at}; r3=frames; goto pc_{entry:x};']
    if raw_input:
        # Host pointers use sizeof(void *); PI32 uses four bytes.
        # Offset is the start of the pattern pointer (76 for snapshot32, 68 otherwise).
        # Relocate a borrowed read-only physical input slice into model SRAM.
        output.insert(-1, f'const int32_t *raw; memcpy(&raw,params+{raw_input_offset}+sizeof(void*),sizeof(raw)); '
                      f'if(raw) memcpy(mem+{raw_at//4},raw,frames*8); '
                      f'mem[{(params_at+raw_input_offset+4)//4}]=raw ? {raw_at} : 0;')
    arg = r'(?:r(?:1[0-5]|[0-9])|sp|-?(?:0x[0-9a-fA-F]+|[0-9]+))'
    memory = rf'([bh]?)\[({arg})(?:\+({arg})(?:<<(\d))?)?\]'
    def operand(expr):
        if re.fullmatch(arg, expr) or re.fullmatch(r"~r\d+", expr):
            return expr
        m = re.fullmatch(memory, expr)
        if not m:
            raise ValueError(expr)
        byte, base, index, shift = m.groups()
        addr = f'({base}+((uint32_t)({index or 0})<<{shift or 0}))'
        if byte == 'h':
            return f'((int16_t*)mem)[{addr}/2]'
        return f'((uint8_t*)mem)[{addr}]' if byte else f'mem[{addr}/4]'
    def statement(ins):
        if ins == "nop": return ";"
        if ins == '[--sp] = rets':
            return 'sp -= 4; mem[sp/4] = rets;'
        if ins == 'pc = [sp++]':
            return 'return_pc = mem[sp/4]; sp += 4; goto return_to_caller;'
        push = re.fullmatch(r'\[--sp\] = \{rets, (.+)\}', ins)
        if push:
            regs = saved_registers(push)
            return ' '.join(f'sp -= 4; mem[sp/4] = {reg};' for reg in ['rets', *reversed(regs)])
        pop = re.fullmatch(r'\{pc, (.+)\} = \[sp\+\+\]', ins)
        if pop:
            regs = saved_registers(pop)
            return ' '.join(f'{reg} = mem[sp/4]; sp += 4;' for reg in [*regs, 'return_pc']) + ' goto return_to_caller;'
        if ins == 'rts':
            return 'return_pc = rets; goto return_to_caller;'
        if re.fullmatch(r'r\d+ = rets', ins):
            raise PcRelativeData(ins)
        part = re.fullmatch(r'(r\d+) = (r\d+)\.(b0|l) \(([su])\)', ins)
        if part:
            dest, source, width, sign = part.groups()
            cast = ('u' if sign == 'u' else '') + ('int8_t' if width == 'b0' else 'int16_t')
            return f'{dest} = ({cast}){source};'
        extract = re.fullmatch(r'(r\d+) = ([su])extra\((r\d+), p:(\d+), l:(\d+)\)', ins)
        if extract:
            dest, sign, source, pos, width = extract.groups()
            if sign == 's':
                left = 32-int(pos)-int(width)
                return f'{dest} = (int32_t)({source} << {left}) >> {32-int(width)};'
            return f'{dest} = ({source} >> {pos}) & {(1 << int(width))-1}u;'
        unary = re.fullmatch(r'(r\d+) = (abs|clz)\((r\d+)\)', ins)
        if unary:
            dest, kind, source = unary.groups()
            rhs = (f'(int32_t){source} < 0 ? 0u-{source} : {source}' if kind == 'abs'
                   else f'{source} ? __builtin_clz({source}) : 32')
            return f'{dest} = {rhs};'
        bit = re.fullmatch(r'(r\d+) = (r\d+) ([&|^]) (~?)\(1 << (r\d+)\)', ins)
        if bit:
            return f'{bit[1]} = {bit[2]} {bit[3]} {bit[4]}(1u << ({bit[5]} & 31));'
        insert = re.fullmatch(r'(r\d+) <= insert\((r\d+), p:(\d+), l:(\d+)\)', ins)
        if insert:
            dest, source, pos, width = insert.groups()
            mask = ((1 << int(width))-1) << int(pos)
            return f'{dest} = ({dest} & ~{mask}u) | (({source} << {pos}) & {mask}u);'
        shift = re.fullmatch(r'(\[.+\]) >>>= (\d+)', ins)
        if shift:
            ptr, bits = shift.groups()
            loc = operand(ptr)
            return f'{loc} = (int32_t){loc} >> {bits};'
        loop = re.fullmatch(r'if \(--(r\d+) != 0\) goto -?\d+ <.* : ([a-f0-9]+) >', ins)
        if loop:
            reg, addr = loop.groups()
            return f'if (--{reg}) goto pc_{addr};'
        bit_if = re.fullmatch(r'if \(\((r\d+) & (r\d+|0x[0-9a-fA-F]+)\) (==|!=) 0\) \{', ins)
        if bit_if:
            return f'if (({bit_if[1]} & {bit_if[2]}) {bit_if[3]} 0) {{'
        test = re.fullmatch(rf'if \(\(({arg}) & ({arg})\) (==|!=) 0\) goto -?\d+ <.* : ([a-f0-9]+) >', ins)
        if test:
            a, mask, op, target = test.groups()
            return f'if (({a} & {mask}) {op} 0) goto pc_{target};'
        post_pair = re.fullmatch(r'd\[(r\d+)\+\+=(\d+)\] = (r\d+)_(r\d+)', ins)
        if post_pair:
            base, step, hi, lo = post_pair.groups()
            return f'mem[{base}/4] = {lo}; mem[{base}/4+1] = {hi}; {base} += {step};'
        move_pair = re.fullmatch(r'(r\d+)_(r\d+) = (r\d+)_(r\d+)', ins)
        if move_pair:
            hi, lo, src_hi, src_lo = move_pair.groups()
            return f'{{ uint32_t high = {src_hi}, low = {src_lo}; {hi} = high; {lo} = low; }}'
        store_pair = re.fullmatch(r'd(\[.+\]) = (r\d+)_(r\d+)', ins)
        if store_pair:
            addr, hi, lo = store_pair.groups()
            return f'{operand(addr)} = {lo}; *(&{operand(addr)}+1) = {hi};'
        pair = re.fullmatch(r'(r\d+)_(r\d+) = d(\[.+\])', ins)
        if pair:
            hi, lo, addr = pair.groups()
            return f'{{uint32_t high = *(&{operand(addr)}+1); {lo} = {operand(addr)}; {hi} = high;}}'
        # Multiple load walks memory in ascending register order. The single
        # + selects ascending addresses, ++ would also update the base.
        multi = re.fullmatch(r'\{(r\d+), (r\d+)\} = \[(r\d+)\+\]', ins)
        if multi:
            hi, lo, base = multi.groups()
            return f'{{ unsigned at = {base}/4; {lo} = mem[at]; {hi} = mem[at+1]; }}'
        descending_load = re.fullmatch(r'\{(r\d+), (r\d+)\} = \[-(r\d+)\]', ins)
        if descending_load:
            hi, lo, base = descending_load.groups()
            return f'{{ unsigned at = {base}/4; {hi} = mem[at-1]; {lo} = mem[at-2]; }}'
        ascending_store = re.fullmatch(r'\[(r\d+)\+\] = \{(r\d+), (r\d+)\}', ins)
        if ascending_store:
            base, hi, lo = ascending_store.groups()
            return f'mem[{base}/4] = {lo}; mem[{base}/4+1] = {hi};'
        multi_store = re.fullmatch(r'\[-(r\d+)\] = \{(r\d+), (r\d+)\}', ins)
        if multi_store:
            base, hi, lo = multi_store.groups()
            return f'mem[{base}/4-1] = {hi}; mem[{base}/4-2] = {lo};'
        zero_pair = re.fullmatch(r'(r\d+)_(r\d+) = 0', ins)
        if zero_pair:
            return f'{zero_pair[1]} = {zero_pair[2]} = 0;'
        pre_store = re.fullmatch(r'([bh]?)\[\+\+(r\d+)=(-?\d+|r\d+)\] = (r\d+)', ins)
        if pre_store:
            width, base, step, src = pre_store.groups()
            loc = operand(f'{width}[{base}]')
            return f'{base} += {step}; {loc} = {src};'
        post_load = re.fullmatch(r'(r\d+) = (b?)\[(r\d+)\+\+=(\d+|r\d+)\](?: \(u\))?', ins)
        if post_load:
            dest, width, base, step = post_load.groups()
            location = operand(f'{width}[{base}]')
            # The destination may also be the stride register. Read both
            # operands before writeback (e.g. r6 = [r4++=r6]).
            if step == dest:
                return f'{{ uint32_t stride = {step}; {dest} = {location}; {base} += stride; }}'
            return f'{dest} = {location}; {base} += {step};'
        pre = re.fullmatch(r'(r\d+) = \[\+\+(r\d+)=(r\d+|-?\d+)\]', ins)
        if pre:
            dst, base, step = pre.groups()
            return f'{base} += {step}; {dst} = mem[{base}/4];'
        byte_pre = re.fullmatch(r'(r\d+) = ([bh])\[\+\+(r\d+)=(\d+|r\d+)\] \(u\)', ins)
        if byte_pre:
            dest, width, base, step = byte_pre.groups()
            loc = operand(f'{width}[{base}]')
            return f'{base} += {step}; {dest} = (uint16_t){loc};'
        post = re.fullmatch(r'([bh]?)\[(r\d+)\+\+=(-?\d+|r\d+)\] = (r\d+)', ins)
        if post:
            width, base, step, src = post.groups()
            return f'{operand(f"{width}[{base}]")} = {src}; {base} += {step};'
        if ins.startswith('goto '):
            return 'goto pc_' + re.fullmatch(r'goto -?\d+ <.* : ([a-f0-9]+) >', ins)[1] + ';'
        branch = re.fullmatch(rf'if([sf]?) \(({arg}) (u?[<>=!]=?|==) ({arg})\) (.*)', ins)
        if branch:
            signed, a, op, b, dest = branch.groups()
            cast = '(int32_t)' if signed else ''
            action = '{' if dest == '{' else 'goto pc_' + re.fullmatch(r'goto -?\d+ <.* : ([a-f0-9]+) >', dest)[1] + ';'
            if signed == 'f':
                unordered = op.startswith('u')
                cond = f'F({a}) {op.lstrip("u")} F({b})'
                if unordered: cond += f' || __builtin_isunordered(F({a}),F({b}))'
                return f'if ({cond}) {action}'
            return f'if ({cast}{a} {op} {cast}{b}) {action}'
        unsigned_half = ins.endswith(' (u)') and ' = h[' in ins
        ins = ins.split(' <module')[0].replace(' (u)', '').replace(' (s)', '')
        assignment = re.fullmatch(r'(.+?) (\+=|\*=|\^=|&=|\|=|<<=|>>=|=) (.+)', ins)
        if not assignment: raise ValueError(ins)
        lhs, op, rhs = assignment.groups()
        conv = re.fullmatch(r'(utof|itof|ftoi|ftou)\((r\d+)\)(?: \(trunc\))?',rhs)
        if conv:
            kind, a = conv.groups()
            rhs = {'utof': f'U((float){a})', 'itof': f'U((float)(int32_t){a})',
                   'ftoi': f'(uint32_t)(int32_t)F({a})', 'ftou': f'(uint32_t)F({a})'}[kind]
            return f'{lhs} = {rhs};'
        fp_limit = re.fullmatch(rf'f(min|max)\(({arg}), ({arg})\)', rhs)
        if fp_limit:
            kind, a, b = fp_limit.groups()
            return f'{lhs} = U(__builtin_f{kind}f(F({a}), F({b})));'
        fp = re.fullmatch(rf'({arg}) ([-+*/]) ({arg}) \(f\)', rhs)
        if fp:
            a, operator, b = fp.groups()
            return f'{lhs} = U(F({a}) {operator} F({b}));'
        calc = re.fullmatch(rf'({arg}) (>>>|>>|<<|\+|-|\*|/|&|\||\^) ({arg}|~r\d+)', rhs)
        limit = re.fullmatch(rf'([su])(max|min)\(({arg}), ({arg})\)', rhs)
        if calc:
            a, operator, b = calc.groups()
            if operator == '>>>': rhs = f'(int32_t){a} >> {b}'
            elif operator == '/': rhs = f'(int32_t){a} / (int32_t){b}'
            else: rhs = f'{a} {operator} {b}'
        elif limit:
            sign, kind, a, b = limit.groups()
            cast = "(int32_t)" if sign == "s" else "(uint32_t)"
            cmp = '>' if kind == 'max' else '<'
            rhs = f'{cast}{a} {cmp} {cast}{b} ? {a} : {b}'
        else:
            rhs = operand(rhs)
            if unsigned_half: rhs = f'(uint16_t){rhs}'
        return f'{operand(lhs)} {op} {rhs};'
    def saved_registers(match):
        registers = []
        for item in match[1].split(', '):
            part = re.fullmatch(r'r(1[0-5]|[0-9])(?:-r(1[0-5]|[0-9]))?', item)
            if not part:
                raise ValueError(match[0])
            high, low = int(part[1]), int(part[2] or part[1])
            if high < low:
                raise ValueError(match[0])
            registers.extend(range(high, low-1, -1))
        if registers != sorted(set(registers), reverse=True):
            raise ValueError(match[0])
        return [f'r{reg}' for reg in reversed(registers)]

    decoded = bytearray()
    return_sites = []
    parallel = None
    for line in dis.splitlines():
        boundary = line.strip().split(' <module')[0]
        if boundary in ('}', '} else {'):
            output.append(boundary)
            continue
        m = re.fullmatch(r'\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s+(.+)', line)
        if not m:
            continue
        addr, raw, ins = m.groups()
        assert int(addr,16) == len(decoded)
        decoded.extend(bytes.fromhex(raw))
        local_call = re.fullmatch(r'call (-?\d+) <[^>]+ : ([0-9a-f]+) >', ins.strip())
        if local_call:
            # The signed displacement is relative to the next instruction.
            target = len(decoded) + int(local_call[1])
            if target != int(local_call[2], 16) or not 0 <= target < len(code) or target % 2:
                raise ValueError(f'Invalid local call at {addr}: {ins}')
            if target == len(decoded):
                raise PcRelativeData(f'Call to next instruction at {addr}: {ins}')
            return_sites.append(len(decoded))
            output.append(f'pc_{addr}: rets = {len(decoded)}; goto pc_{target:x};')
            continue
        ins = re.sub(r' # <module[^>]*>', ' #', ins)
        if ins.endswith(' #'):
            # Both issue slots read their operands before either writes back.
            pair_move = re.fullmatch(r'(r\d+)_(r\d+) = (r\d+)_(r\d+)\s+#', ins)
            if pair_move:
                hi, lo, src_hi, src_lo = pair_move.groups()
                output.append(f'pc_{addr}: tmp_hi = {src_hi}; tmp = {src_lo};')
                parallel = [f'{hi} = tmp_hi;', f'{lo} = tmp;']
                continue
            pair_zero = re.fullmatch(r'(r\d+)_(r\d+) = 0\s+#', ins)
            if pair_zero:
                output.append(f'pc_{addr}: ;')
                parallel = [f'{pair_zero[1]} = {pair_zero[2]} = 0;']
                continue
            first = statement(ins[:-2].strip())
            add = re.fullmatch(r'(r\d+) (<<|>>|[+*&|^])= (.+);', first)
            if add: first = f'{add[1]} = {add[1]} {add[2]} {add[3]};'
            m = re.fullmatch(r'(r\d+) = (.+);', first)
            if not m: raise ValueError(first)
            dest, rhs = m.groups()
            parallel = [f'{dest} = tmp;']
            output.append(f'pc_{addr}: tmp = {rhs};')
            continue
        result = statement(ins.strip())
        output.append(f'pc_{addr}: {result}')
        if parallel:
            output.extend(parallel)
            parallel = None
    assert decoded == code and parallel is None
    output += ['return_to_caller: switch (return_pc) {',
               f'case UINT32_MAX: {save}',
               *(f'case {site}: goto pc_{site:x};' for site in return_sites),
               'default: abort();', '}']
    if count_instructions:
        output.insert(3, 'unsigned instruction_count;')
        output = [re.sub(r'^(pc_[0-9a-f]+: )', r'\1++instruction_count; ', line)
                  for line in output]
    (work/"model.c").write_text('\n'.join(output + ['}']))
    library = work/"model.so"
    subprocess.run([os.environ.get("CC","cc"), "-std=c11", "-ffp-contract=off", "-fno-strict-aliasing", "-O2", "-fPIC", "-shared",
                    "model.c", "-o", library], cwd=work, check=True)
    return ctypes.CDLL(str(library))
