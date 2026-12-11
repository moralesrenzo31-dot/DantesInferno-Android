#!/usr/bin/env python3

import os
import re
import sys
import glob

def find_file_containing(gen_dir, pattern):
    for filepath in sorted(glob.glob(os.path.join(gen_dir, 'dantes_inferno_recomp.*.cpp'))):
        with open(filepath, 'r', encoding='utf-8') as f:
            content = f.read()
        if re.search(pattern, content):
            return filepath, content
    return None, None

def find_next_func_offset(content, start_pos):
    m = re.search(r'\nDEFINE_REX_(?:HOT_(?:FALLBACK_)?)?FUNC\(', content[start_pos:])
    return (start_pos + m.start()) if m else len(content)

def apply_patch(filepath, content, check_pattern, find_regex, replacement, description):
    if not filepath:
        print(f"  WARNING: File not found for: {description}")
        return content
    if re.search(check_pattern, content):
        print(f"  Already applied: {description}")
        return content
    match = re.search(find_regex, content, re.DOTALL)
    if match:
        content = re.sub(find_regex, replacement, content, flags=re.DOTALL)
        with open(filepath, 'w', encoding='utf-8') as f:
            f.write(content)
        print(f"  Applied: {description} ({os.path.basename(filepath)})")
    else:
        print(f"  WARNING: Pattern not found: {description} ({os.path.basename(filepath)})")
    return content

def main():
    project_root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    gen_dir = os.path.join(project_root, 'generated', 'default')

    if not os.path.isdir(gen_dir):
        print(f"ERROR: Generated directory not found: {gen_dir}", file=sys.stderr)
        sys.exit(1)

    # 1. Remove broken in-callee setjmp from sub_82701240 (setjmp inside a callee
    #    frame is UB once sub_82701240 returns; all 4 callers perform in-frame setjmp).
    filepath, content = find_file_containing(gen_dir, r'DEFINE_REX_FUNC\(sub_82701240\)')
    if filepath:
        if 'FiberSetjmp' in content:
            new_content, n_rep = re.subn(
                r'(REX_STORE_U32\(ctx\.r3\.u32 \+ 312, ctx\.r0\.u32\);\n)'
                r'\t\{\n\t\tint fiber_ret = FiberSetjmp\(ctx\.r3\.u32\);\n.*?\t\}\n'
                r'(\t// li r3,0)',
                r'\g<1>\g<2>',
                content,
                flags=re.DOTALL,
            )
            if n_rep:
                with open(filepath, 'w', encoding='utf-8') as f:
                    f.write(new_content)
                print(f"  Applied: sub_82701240: removed broken in-callee FiberSetjmp ({os.path.basename(filepath)})")
            else:
                print(f"  WARNING: FiberSetjmp found in sub_82701240 but cleanup pattern did not match ({os.path.basename(filepath)})")
        else:
            print("  Already applied: sub_82701240: clean register-save-only setjmp (no in-callee setjmp)")

    # 2. Patch ALL 4 callers of sub_82701240 with nested, key-matched in-frame setjmp
    #    backed by function-scoped RAII FiberJmpGuard.
    setjmp_callers = (
        ('sub_8267ACC8', '0x8267AD1C'),
        ('sub_82690348', '0x82690388'),
        ('sub_823EBCA8', '0x823EBCE8'),
        ('sub_8267BA38', '0x8267BAD0'),
    )
    for caller_fn, lr_addr in setjmp_callers:
        filepath, content = find_file_containing(gen_dir, rf'DEFINE_REX_FUNC\({caller_fn}\)')
        if not filepath:
            print(f"  WARNING: File not found for setjmp caller {caller_fn}")
            continue
        fn_start = content.find(f'DEFINE_REX_FUNC({caller_fn})')
        fn_end = find_next_func_offset(content, fn_start + 20)
        fn_body = content[fn_start:fn_end]
        if 'fiber_jmp_guard_.arm(' in fn_body:
            # Clean up any stray double closing brace left by an earlier migration
            fixed_body = fn_body.replace(
                '\t\t\t\tFiberRestoreContext(ctx, base);\n'
                '\t\t\t}\n'
                '\t\t}\n'
                '\t}\n'
                '\t}\n',
                '\t\t\t\tFiberRestoreContext(ctx, base);\n'
                '\t\t\t}\n'
                '\t\t}\n'
                '\t}\n',
            )
            if fixed_body != fn_body:
                content = content[:fn_start] + fixed_body + content[fn_end:]
                with open(filepath, 'w', encoding='utf-8') as f:
                    f.write(content)
                print(f"  Applied: {caller_fn}: removed stray closing brace ({os.path.basename(filepath)})")
            else:
                print(f"  Already applied: {caller_fn}: nested in-frame setjmp with FiberJmpGuard")
            continue
        new_body = fn_body
        if 'FiberJmpGuard fiber_jmp_guard_;' not in new_body:
            new_body = re.sub(
                rf'(DEFINE_REX_FUNC\({caller_fn}\) \{{\n\tREX_FUNC_PROLOGUE\(\);\n)',
                r'\g<1>\tFiberJmpGuard fiber_jmp_guard_;\n',
                new_body,
                count=1,
            )
        call_pat = (
            rf'(\tctx\.lr = {lr_addr};\n)'
            r'(?:'
            r'\tg_setjmp_ctx_addr = ctx\.r3\.u32;\n'
            r'\tsub_82701240\(ctx, base\);\n'
            r'\t\{\n\t\tint fiber_ret = setjmp\(g_fiber_jmp_buf\);\n.*?\n\t\}\n'
            r'|'
            r'\tsub_82701240\(ctx, base\);\n'
            r')'
        )
        call_repl = (
            r'\g<1>\t{\n'
            r'\t\tconst uint32_t fiber_ctx_ea = ctx.r3.u32;\n'
            r'\t\tsub_82701240(ctx, base);\n'
            r'\t\tif (jmp_buf* fiber_jb = fiber_jmp_guard_.arm(fiber_ctx_ea, ctx)) {\n'
            r'\t\t\tif (setjmp(*fiber_jb) != 0) {\n'
            r'\t\t\t\tFiberRestoreContext(ctx, base);\n'
            r'\t\t\t}\n'
            r'\t\t}\n'
            r'\t}\n'
        )
        new_body, n_rep = re.subn(call_pat, call_repl, new_body, count=1, flags=re.DOTALL)
        if n_rep:
            content = content[:fn_start] + new_body + content[fn_end:]
            with open(filepath, 'w', encoding='utf-8') as f:
                f.write(content)
            print(f"  Applied: {caller_fn}: nested in-frame setjmp with FiberJmpGuard ({os.path.basename(filepath)})")
        else:
            print(f"  WARNING: Pattern not found for setjmp caller {caller_fn} ({os.path.basename(filepath)})")

    # 3. Pass both guest jmp_buf EA (ctx.r7.u32) and normalized return value (ctx.r6.u64) to FiberLongjmp.
    filepath, content = find_file_containing(gen_dir, r'DEFINE_REX_FUNC\(sub_82700CE0\)')
    if filepath:
        content = apply_patch(filepath, content,
            r'FiberLongjmp\(ctx\.r7\.u32, ctx\.r6\.u64\)',
            r'(ctx\.r3\.u64 = ctx\.r6\.u64;\n)(?:\s*// blr \n\s*return;\n|\s*FiberLongjmp\([^)]+\);\n\s*return;\n)(loc_82700FCC:)',
            r'''\g<1>	FiberLongjmp(ctx.r7.u32, ctx.r6.u64);
	return;
\g<2>''',
            "sub_82700CE0: key-matched FiberLongjmp(ctx.r7.u32, ctx.r6.u64)")

    filepath, content = find_file_containing(gen_dir, r'DEFINE_REX_FUNC\(sub_82678D78\)')
    if filepath:
        content = apply_patch(filepath, content,
            r'sub_82700CE0\(ctx, base\);\n\s*return;\n\}',
            r'(sub_82700CE0\(ctx, base\);)\n\}',
            r'''\g<1>
	return;
}''',
            "sub_82678D78: return after sub_82700CE0")

    # 4. Place OnGuestVdSwap() AFTER GPU ringbuffer kickoff (sub_82659730 at lr=0x8265FF60)
    #    in sub_8265F9B0 so Adreno executes the frame in parallel during any frame-cap sleep.
    filepath, content = find_file_containing(gen_dir, r'__imp__VdSwap\(ctx, base\);')
    if filepath:
        if '\t__imp__VdSwap(ctx, base);\n\tOnGuestVdSwap();\n' in content:
            content = content.replace(
                '\t__imp__VdSwap(ctx, base);\n\tOnGuestVdSwap();\n',
                '\t__imp__VdSwap(ctx, base);\n',
                1,
            )
            with open(filepath, 'w', encoding='utf-8') as f:
                f.write(content)
            print(f"  Applied: VdSwap: removed pre-ring-kickoff OnGuestVdSwap() ({os.path.basename(filepath)})")
        content = apply_patch(filepath, content,
            r'ctx\.lr = 0x8265FF60;\n\tsub_82659730\(ctx, base\);\n\tOnGuestVdSwap\(\);',
            r'(\tctx\.lr = 0x8265FF60;\n\tsub_82659730\(ctx, base\);\n)',
            r'\g<1>\tOnGuestVdSwap();\n',
            "sub_8265F9B0: OnGuestVdSwap() after GPU ringbuffer kickoff (sub_82659730)")

    # 4b. Pass 8 [P0]: Native GPU-side 30.00 FPS via Dante's own D3D9 PresentationInterval
    #     (dev+13804 via sub_8265D790 in sub_82517588): 2 VBlanks on 60 Hz VBlank = 30.00 FPS
    #     with ZERO CPU sleep_until and ZERO VP6 20 FPS cadence snap.
    filepath, content = find_file_containing(gen_dir, r'DEFINE_REX_FUNC\(sub_82517588\)')
    if filepath:
        content = apply_patch(filepath, content,
            r'ctx\.r4\.s64 = GetGuestPresentationInterval\(\);\n\t// lwz r3,20508\(r31\)\n\tctx\.r3\.u64 = REX_LOAD_U32\(ctx\.r31\.u32 \+ 20508\);\n\t// bl 0x8265d790\n\tctx\.lr = 0x825176B8;\n\tsub_8265D790\(ctx, base\);',
            r'(\t// li r4,0\n)\tctx\.r4\.s64 = 0;(\n\t// lwz r3,20508\(r31\)\n\tctx\.r3\.u64 = REX_LOAD_U32\(ctx\.r31\.u32 \+ 20508\);\n\t// bl 0x8265d790\n\tctx\.lr = 0x825176B8;\n\tsub_8265D790\(ctx, base\);)',
            r'\g<1>\tctx.r4.s64 = GetGuestPresentationInterval();\g<2>',
            "sub_82517588: native D3D9 PresentationInterval via GetGuestPresentationInterval()")

    # Fix vpkuwus in-place aliasing in VP6 video decoder (green artifacts fix)
    vpkuwus_pattern = re.compile(
        r'(\t// vpkuwus128 (v\d+),(v\d+),(v\d+)\n)'
        r'(\tctx\.\w+\.u16\[7\] = [^\n]+\n'
        r'\tctx\.\w+\.u16\[3\] = [^\n]+\n'
        r'\tctx\.\w+\.u16\[6\] = [^\n]+\n'
        r'\tctx\.\w+\.u16\[2\] = [^\n]+\n'
        r'\tctx\.\w+\.u16\[5\] = [^\n]+\n'
        r'\tctx\.\w+\.u16\[1\] = [^\n]+\n'
        r'\tctx\.\w+\.u16\[4\] = [^\n]+\n'
        r'\tctx\.\w+\.u16\[0\] = [^\n]+)'
    )
    for fpath in sorted(glob.glob(os.path.join(gen_dir, 'dantes_inferno_recomp.*.cpp'))):
        with open(fpath, 'r', encoding='utf-8') as f:
            fcontent = f.read()
        if vpkuwus_pattern.search(fcontent):
            def repl_vpkuwus(m):
                comment = m.group(1)
                vd = m.group(2)
                va = m.group(3)
                vb = m.group(4)
                return f"{comment}\tsimde_mm_store_si128((simde__m128i*)ctx.{vd}.u16, simde_mm_packus_epi32(simde_mm_min_epu32(simde_mm_load_si128((simde__m128i*)ctx.{vb}.u32), simde_mm_set1_epi32(0xFFFF)), simde_mm_min_epu32(simde_mm_load_si128((simde__m128i*)ctx.{va}.u32), simde_mm_set1_epi32(0xFFFF))));"
            new_fcontent = vpkuwus_pattern.sub(repl_vpkuwus, fcontent)
            if new_fcontent != fcontent:
                with open(fpath, 'w', encoding='utf-8') as f:
                    f.write(new_fcontent)
                print(f"  Applied: vpkuwus in-place aliasing fix ({os.path.basename(fpath)})")

    # Accelerate big-endian VMX byte-reversals & unaligned mask permutes with native ARM64 NEON helpers
    bswap_pattern = re.compile(
        r'simde_mm_shuffle_epi8\((simde_mm_load_si128\(\(simde__m128i\*\)(?:REX_RAW_ADDR\([^)]+\)|ctx\.\w+\.\w+)\)),\s*simde_mm_load_si128\(\(simde__m128i\*\)VectorMaskL\)\)'
    )
    vtbl_pattern = re.compile(
        r'simde_mm_shuffle_epi8\((simde_mm_load_si128\(\(simde__m128i\*\)(?:REX_RAW_ADDR\([^)]+\)|ctx\.\w+\.\w+)\)),\s*(simde_mm_load_si128\(\(simde__m128i\*\)&VectorMask[LR]\[[^\]]+\]\))\)'
    )
    bswap_total = 0
    vtbl_total = 0
    for fpath in sorted(glob.glob(os.path.join(gen_dir, 'dantes_inferno_recomp.*.cpp'))):
        with open(fpath, 'r', encoding='utf-8') as f:
            fcontent = f.read()
        new_fcontent, n_bswap = bswap_pattern.subn(r'::rex::ppc::rex_bswap128(\1)', fcontent)
        new_fcontent, n_vtbl = vtbl_pattern.subn(r'::rex::ppc::rex_vtbl128(\1, \2)', new_fcontent)
        if n_bswap or n_vtbl:
            with open(fpath, 'w', encoding='utf-8') as f:
                f.write(new_fcontent)
            bswap_total += n_bswap
            vtbl_total += n_vtbl
    if bswap_total or vtbl_total:
        print(f"  Applied: ARM64 NEON rex_bswap128 ({bswap_total}) and rex_vtbl128 ({vtbl_total})")
    else:
        print("  Already applied: ARM64 NEON rex_bswap128 / rex_vtbl128")

    # Native ARM64 fast paths for hottest recompiled CRT / XTL / audio routines
    # Pass 8 [P1]: Use DEFINE_REX_HOT_FUNC (unconditional) and DEFINE_REX_HOT_FALLBACK_FUNC
    # (conditional with noinline/cold __imp__ fallback) so ThinLTO inlines hot CRT fast paths
    # across all 114 translation units without weak/noinline barriers or cold fallback bloat.
    crt_unconditional_hot = (
        ('sub_82170000', 'FastGuestHashLower65599(ctx, base);\n\treturn;',
         "sub_82170000: ThinLTO-inlineable native case-insensitive 65599 string hash (1,518 call sites)"),
        ('sub_826FC5A8', 'FastGuestFloor(ctx);\n\treturn;',
         "sub_826FC5A8: ThinLTO-inlineable native ARM64 frintm floor(double) (40 call sites)"),
    )
    for fn_name, snippet, desc in crt_unconditional_hot:
        filepath, content = find_file_containing(gen_dir, rf'DEFINE_REX_(?:HOT_)?FUNC\({fn_name}\)')
        if filepath:
            first_line = snippet.splitlines()[0]
            content = apply_patch(filepath, content,
                rf'DEFINE_REX_HOT_FUNC\({fn_name}\) \{{\n\tREX_FUNC_PROLOGUE\(\);\n\t{re.escape(first_line)}',
                rf'DEFINE_REX_(?:HOT_)?FUNC\({fn_name}\) \{{\n\tREX_FUNC_PROLOGUE\(\);\n(?:\t{re.escape(snippet)}\n)?',
                f'DEFINE_REX_HOT_FUNC({fn_name}) {{\n\tREX_FUNC_PROLOGUE();\n\t{snippet}\n',
                desc)

    crt_conditional_hot = (
        ('sub_826FF020', 'FastGuestMemset(ctx, base)',
         "sub_826FF020: ThinLTO-inlineable native ARM64 NEON memset + cold fallback (593 call sites)"),
        ('sub_826FF1E0', 'FastGuestMemcpy(ctx, base)',
         "sub_826FF1E0: ThinLTO-inlineable native ARM64 NEON memmove + cold fallback (1,026 call sites)"),
        ('sub_826A6A28', 'FastGuestMemset(ctx, base)',
         "sub_826A6A28: ThinLTO-inlineable native ARM64 NEON XMemSet + cold fallback (107 call sites)"),
        ('sub_826A6EB8', 'FastGuestMemcpy(ctx, base)',
         "sub_826A6EB8: ThinLTO-inlineable native ARM64 NEON XMemCpy + cold fallback (89 call sites)"),
        ('sub_826FF668', 'FastGuestMemcpy(ctx, base)',
         "sub_826FF668: ThinLTO-inlineable native ARM64 NEON memcpy variant + cold fallback (76 call sites)"),
        ('sub_826FC7E0', 'FastGuestMemcpy(ctx, base)',
         "sub_826FC7E0: ThinLTO-inlineable native ARM64 NEON memmove + cold fallback (58 call sites)"),
        ('sub_826FB758', 'FastGuestStrncpy(ctx, base)',
         "sub_826FB758: ThinLTO-inlineable native ARM64 strncpy + cold fallback (132 call sites)"),
        ('sub_826FBAF0', 'FastGuestStricmp(ctx, base)',
         "sub_826FBAF0: ThinLTO-inlineable native ARM64 _stricmp + cold fallback (103 call sites)"),
        ('sub_826FCD00', 'FastGuestStrchr(ctx, base)',
         "sub_826FCD00: ThinLTO-inlineable native ARM64 strchr + cold fallback (35 call sites)"),
    )
    for fn_name, fast_expr, desc in crt_conditional_hot:
        filepath, content = find_file_containing(
            gen_dir, rf'DEFINE_REX_(?:HOT_(?:FALLBACK_)?)?FUNC\({fn_name}\b'
        )
        if filepath:
            content = apply_patch(filepath, content,
                rf'DEFINE_REX_HOT_FALLBACK_FUNC\({fn_name}, {re.escape(fast_expr)}\)',
                rf'DEFINE_REX_(?:HOT_)?FUNC\({fn_name}\) \{{\n\tREX_FUNC_PROLOGUE\(\);\n(?:\tif \({re.escape(fast_expr)}\) return;\n)?',
                f'DEFINE_REX_HOT_FALLBACK_FUNC({fn_name}, {fast_expr}) {{\n\tREX_FUNC_PROLOGUE();\n',
                desc)

    filepath, content = find_file_containing(gen_dir, r'DEFINE_REX_FUNC\(sub_826D32F8\)')
    if filepath:
        content = apply_patch(filepath, content,
            r'FastAudioDeinterleave256x6',
            r'(\t// lwz r10,24\(r31\)\n\tctx\.r10\.u64 = REX_LOAD_U32\(ctx\.r31\.u32 \+ 24\);\n)\t// addi r11,r1,1888\n.*?// bne 0x826d338c\n\tif \(!ctx\.cr0\.eq\) goto loc_826D338C;\n',
            r'\g<1>\tFastAudioDeinterleave256x6(ctx.r10.u32, ctx.r1.u32 + 1888, base);\n',
            "sub_826D32F8: native 256x6 audio planar deinterleave (eliminates 288k FPSCR/bswap/s)")

    # Lock-free guest CAS atomics + non-volatile REX_STACK_LOAD/STORE macros for prologue/epilogue helpers
    pch_path = os.path.join(gen_dir, 'dantes_inferno_pch.h')
    if os.path.exists(pch_path):
        with open(pch_path, 'r', encoding='utf-8') as f:
            pch_content = f.read()
        pch_content = apply_patch(pch_path, pch_content,
            r'#define DEFINE_REX_HOT_FUNC\(',
            r'(#define DEFINE_REX_FUNC\(name\)[^\n]*\\\n\s*__attribute__\(\(alias\("__imp__" #name\)\)\)[^\n]*\\\n\s*__attribute__\(\(weak, noinline\)\) extern "C" REX_FUNC\(name\);[^\n]*\\\n\s*REX_EXTERN\(__imp__##name\)\n#endif\n#endif\n)',
            r'\g<1>\n'
            r'// Strong, non-weak, inlineable guest helper definitions for unhooked hot helpers\n'
            r'// (__save*/__rest* and native CRT fast paths) so ThinLTO can inline across TUs.\n'
            r'#ifndef DEFINE_REX_HOT_FUNC\n'
            r'#define DEFINE_REX_HOT_FUNC(name) \\\n'
            r'  REX_EXTERN(name)\n'
            r'#endif\n'
            r'\n'
            r'#ifndef DEFINE_REX_HOT_FALLBACK_FUNC\n'
            r'#if defined(__clang__) || defined(__GNUC__)\n'
            r'#define REX_COLD_NOINLINE __attribute__((noinline, cold))\n'
            r'#elif defined(_MSC_VER)\n'
            r'#define REX_COLD_NOINLINE __declspec(noinline)\n'
            r'#else\n'
            r'#define REX_COLD_NOINLINE\n'
            r'#endif\n'
            r'#define DEFINE_REX_HOT_FALLBACK_FUNC(name, fastpath_expr) \\\n'
            r'  extern "C" REX_COLD_NOINLINE REX_FUNC(__imp__##name);   \\\n'
            r'  REX_EXTERN(name) {                                      \\\n'
            r'    REX_FUNC_PROLOGUE();                                  \\\n'
            r'    if (fastpath_expr) [[likely]] return;                 \\\n'
            r'    __imp__##name(ctx, base);                             \\\n'
            r'  }                                                       \\\n'
            r'  extern "C" REX_COLD_NOINLINE REX_FUNC(__imp__##name)\n'
            r'#endif\n',
            "dantes_inferno_pch.h: add DEFINE_REX_HOT_FUNC & DEFINE_REX_HOT_FALLBACK_FUNC for ThinLTO inlining")
        pch_content = apply_patch(pch_path, pch_content,
            r'#define REX_CHECK_GLOBAL_LOCK\(\) \(0x8000ull\)',
            r'#define REX_CHECK_GLOBAL_LOCK\(\).*?#define REX_LEAVE_GLOBAL_LOCK\(\).*?while \(0\)',
            '#define REX_CHECK_GLOBAL_LOCK() (0x8000ull)\n'
            '#define REX_ENTER_GLOBAL_LOCK() ((void)0)\n'
            '#define REX_LEAVE_GLOBAL_LOCK() ((void)0)',
            "dantes_inferno_pch.h: lock-free hardware CAS atomics (eliminates 419 global mutex sites)")
        pch_content = apply_patch(pch_path, pch_content,
            r'#define REX_STACK_LOAD_U32\(',
            r'(#define REX_STORE_U64\(x, y\)[^\n]*\n)',
            r'\g<1>\n'
            r'// Non-volatile big-endian stack spill accessors (ONLY for __save*/__rest* prologue/epilogue helpers)\n'
            r'#define REX_STACK_LOAD_U32(x) __builtin_bswap32(*(u32*)(base + (u32)(x) + REX_PHYS_HOST_OFFSET(x)))\n'
            r'#define REX_STACK_LOAD_U64(x) __builtin_bswap64(*(u64*)(base + (u32)(x) + REX_PHYS_HOST_OFFSET(x)))\n'
            r'#define REX_STACK_STORE_U32(x, y) (*(u32*)(base + (u32)(x) + REX_PHYS_HOST_OFFSET(x)) = __builtin_bswap32(y))\n'
            r'#define REX_STACK_STORE_U64(x, y) (*(u64*)(base + (u32)(x) + REX_PHYS_HOST_OFFSET(x)) = __builtin_bswap64(y))\n',
            "dantes_inferno_pch.h: add non-volatile REX_STACK_LOAD/STORE_U32/U64 macros")

    # Replace unbounded Presentation & Job Manager spin-waits (// db16cyc emitted as 0-op NOP)
    # with adaptive ARM64 yield -> sched_yield -> 25us nanosleep backoff.
    filepath, content = find_file_containing(gen_dir, r'DEFINE_REX_FUNC\(sub_82674D20\)')
    if filepath:
        content = apply_patch(filepath, content,
            r'FastGuestSpinWait\(rex_spin_\)',
            r'(DEFINE_REX_FUNC\(sub_82674D20\) \{\n\tREX_FUNC_PROLOGUE\(\);\n)',
            r'\g<1>\tuint32_t rex_spin_ = 0;\n',
            "sub_82674D20: add adaptive spin counter for Presentation barrier")
        content = apply_patch(filepath, content,
            r'if \(!ctx\.cr0\.eq\) goto loc_82674D60;\n\t// db16cyc \n\tFastGuestSpinWait\(rex_spin_\);',
            r'(if \(!ctx\.cr0\.eq\) goto loc_82674D60;\n\t// db16cyc \n)',
            r'\g<1>\tFastGuestSpinWait(rex_spin_);\n',
            "sub_82674D20: Presentation loc_82674D3C barrier spin backoff")
        content = apply_patch(filepath, content,
            r'loc_82674F6C:\n\t// db16cyc \n\tFastGuestSpinWait\(rex_spin_\);',
            r'(loc_82674F6C:\n\t// db16cyc \n)',
            r'\g<1>\tFastGuestSpinWait(rex_spin_);\n',
            "sub_82674D20: Presentation loc_82674F6C barrier spin backoff")
        content = apply_patch(filepath, content,
            r'if \(!ctx\.cr6\.eq\) \{ FastGuestSpinWait\(rex_spin_\); goto loc_82674D68; \}',
            r'if \(!ctx\.cr6\.eq\) goto loc_82674D68;',
            r'if (!ctx.cr6.eq) { FastGuestSpinWait(rex_spin_); goto loc_82674D68; }',
            "sub_82674D20: Presentation loc_82674D68 CAS spinlock backoff")
        content = apply_patch(filepath, content,
            r'if \(!ctx\.cr6\.eq\) \{ FastGuestSpinWait\(rex_spin_\); goto loc_82674F7C; \}',
            r'if \(!ctx\.cr6\.eq\) goto loc_82674F7C;',
            r'if (!ctx.cr6.eq) { FastGuestSpinWait(rex_spin_); goto loc_82674F7C; }',
            "sub_82674D20: Presentation loc_82674F7C CAS spinlock backoff")
        content = apply_patch(filepath, content,
            r'loc_82674DC4:\n\trex_spin_ = 0;',
            r'(loc_82674DC4:\n)',
            r'\g<1>\trex_spin_ = 0;\n',
            "sub_82674D20: reset spin counter at loc_82674DC4")
        content = apply_patch(filepath, content,
            r'loc_82674FCC:\n\trex_spin_ = 0;',
            r'(loc_82674FCC:\n)',
            r'\g<1>\trex_spin_ = 0;\n',
            "sub_82674D20: reset spin counter at loc_82674FCC")

    for barrier_fn in ('sub_823AFD58', 'sub_823B00D0', 'sub_823B0FA8', 'sub_823B11D8'):
        filepath, content = find_file_containing(gen_dir, rf'DEFINE_REX_FUNC\({barrier_fn}\)')
        if filepath:
            fn_start = content.find(f'DEFINE_REX_FUNC({barrier_fn})')
            fn_end = find_next_func_offset(content, fn_start + 20)
            fn_body = content[fn_start:fn_end]
            if 'FastGuestSpinWait(rex_spin_)' not in fn_body:
                new_body = re.sub(
                    rf'(DEFINE_REX_FUNC\({barrier_fn}\) \{{\n\tREX_FUNC_PROLOGUE\(\);\n)',
                    r'\g<1>\tuint32_t rex_spin_ = 0;\n',
                    fn_body,
                    count=1,
                )
                new_body = re.sub(
                    r'(\t// db16cyc \n)',
                    r'\g<1>\tFastGuestSpinWait(rex_spin_);\n',
                    new_body,
                )
                if new_body != fn_body:
                    content = content[:fn_start] + new_body + content[fn_end:]
                    with open(filepath, 'w', encoding='utf-8') as f:
                        f.write(content)
                    print(f"  Applied: {barrier_fn}: EARSJob/JobManager barrier spin backoff")
            else:
                print(f"  Already applied: {barrier_fn}: EARSJob/JobManager barrier spin backoff")

    # Pass 6/11: Replace GPU fence spin-wait in sub_8265B4A0 with timebase-keyed futex wait
    filepath, content = find_file_containing(gen_dir, r'DEFINE_REX_FUNC\(sub_8265B4A0\)')
    if filepath:
        content = apply_patch(filepath, content,
            r'FastGuestFenceSpinWait(?:Fixed)?\(ctx\.r31\.u32,',
            r'(?:\t// li r11,4\n\tctx\.r11\.s64 = 4;\n\t// mtctr r11\n\tctx\.ctr\.u64 = ctx\.r11\.u64;\nloc_8265B4C0:.*?\tif \(ctx\.ctr\.u32 != 0\) goto loc_8265B4C0;|\tctx\.ctr\.u64 = 0;\n\tFastGuestFenceSpinWait\(ctx\.r31\.u32\);)',
            '\tctx.ctr.u64 = 0;\n\tdantes::FastGuestFenceSpinWaitFixed(ctx.r31.u32, REX_LOAD_U32(ctx.r31.u32 + 20));',
            "sub_8265B4A0: state-tracked adaptive GPU fence spin-wait backoff")

    # Pass 6: Replace Job Manager empty work-steal loop in sub_823AFA10 (burned 52% CPU)
    # with adaptive FastGuestSpinWait(rex_spin_), resetting immediately when any job is dispatched.
    filepath, content = find_file_containing(gen_dir, r'DEFINE_REX_FUNC\(sub_823AFA10\)')
    if filepath:
        fn_start = content.find('DEFINE_REX_FUNC(sub_823AFA10)')
        fn_end = find_next_func_offset(content, fn_start + 20)
        fn_body = content[fn_start:fn_end]
        if 'FastGuestSpinWait(rex_spin_)' not in fn_body:
            new_body = re.sub(
                r'(DEFINE_REX_FUNC\(sub_823AFA10\) \{\n\tREX_FUNC_PROLOGUE\(\);\n)',
                r'\g<1>\tuint32_t rex_spin_ = 0;\n',
                fn_body,
                count=1,
            )
            # Reset spin counter when sub_823AFD58 or sub_823B04B0 completed work
            new_body = new_body.replace(
                '\tsub_823AFD58(ctx, base);\n\t// clrlwi. r11,r3,24\n\tctx.r11.u64 = ctx.r3.u32 & 0xFF;\n\tctx.cr0.compare<int32_t>(ctx.r11.s32, 0, ctx.xer);\n\t// bne 0x823afaa8\n\tif (!ctx.cr0.eq) goto loc_823AFAA8;',
                '\tsub_823AFD58(ctx, base);\n\t// clrlwi. r11,r3,24\n\tctx.r11.u64 = ctx.r3.u32 & 0xFF;\n\tctx.cr0.compare<int32_t>(ctx.r11.s32, 0, ctx.xer);\n\t// bne 0x823afaa8\n\tif (!ctx.cr0.eq) { rex_spin_ = 0; goto loc_823AFAA8; }',
                1,
            )
            new_body = new_body.replace(
                'loc_823AFBD8:\n\t// clrlwi. r11,r3,24\n\tctx.r11.u64 = ctx.r3.u32 & 0xFF;\n\tctx.cr0.compare<int32_t>(ctx.r11.s32, 0, ctx.xer);\n\t// bne 0x823afaa8\n\tif (!ctx.cr0.eq) goto loc_823AFAA8;',
                'loc_823AFBD8:\n\t// clrlwi. r11,r3,24\n\tctx.r11.u64 = ctx.r3.u32 & 0xFF;\n\tctx.cr0.compare<int32_t>(ctx.r11.s32, 0, ctx.xer);\n\t// bne 0x823afaa8\n\tif (!ctx.cr0.eq) { rex_spin_ = 0; goto loc_823AFAA8; }',
                1,
            )
            # Idle backoff when queue is empty and no timeout callback is active
            new_body = new_body.replace(
                '\t// beq cr6,0x823afaa8\n\tif (ctx.cr6.eq) goto loc_823AFAA8;',
                '\t// beq cr6,0x823afaa8\n\tif (ctx.cr6.eq) { FastGuestSpinWait(rex_spin_); goto loc_823AFAA8; }',
                1,
            )
            # Idle backoff while waiting for timeout threshold
            new_body = new_body.replace(
                '\t// blt cr6,0x823afaa8\n\tif (ctx.cr6.lt) goto loc_823AFAA8;',
                '\t// blt cr6,0x823afaa8\n\tif (ctx.cr6.lt) { FastGuestSpinWait(rex_spin_); goto loc_823AFAA8; }',
                1,
            )
            # Idle backoff after timeout callback returns keep-waiting
            new_body = new_body.replace(
                '\tREX_CALL_INDIRECT_FUNC(ctx.ctr.u32);\n\t// clrlwi. r11,r3,24\n\tctx.r11.u64 = ctx.r3.u32 & 0xFF;\n\tctx.cr0.compare<int32_t>(ctx.r11.s32, 0, ctx.xer);\n\t// bne 0x823afaa8\n\tif (!ctx.cr0.eq) goto loc_823AFAA8;',
                '\tREX_CALL_INDIRECT_FUNC(ctx.ctr.u32);\n\t// clrlwi. r11,r3,24\n\tctx.r11.u64 = ctx.r3.u32 & 0xFF;\n\tctx.cr0.compare<int32_t>(ctx.r11.s32, 0, ctx.xer);\n\t// bne 0x823afaa8\n\tif (!ctx.cr0.eq) { FastGuestSpinWait(rex_spin_); goto loc_823AFAA8; }',
                1,
            )
            # Reset spin counter when a job is claimed
            new_body = new_body.replace(
                'loc_823AFC70:\n',
                'loc_823AFC70:\n\trex_spin_ = 0;\n',
                1,
            )
            if new_body != fn_body:
                content = content[:fn_start] + new_body + content[fn_end:]
                with open(filepath, 'w', encoding='utf-8') as f:
                    f.write(content)
                print(f"  Applied: sub_823AFA10: Job Manager idle work-steal backoff ({os.path.basename(filepath)})")
        else:
            print("  Already applied: sub_823AFA10: Job Manager idle work-steal backoff")

    # Replace remaining short/counted db16cyc backoff loops (XTL spinlocks, GPU fence, RwAudioCore)
    # with pure ARM64 `yield` (0 syscalls, 0 sleep) so Clang -O3 preserves backoff without stalling audio.
    db16_yield_total = 0
    for fpath in sorted(glob.glob(os.path.join(gen_dir, 'dantes_inferno_recomp.*.cpp'))):
        with open(fpath, 'r', encoding='utf-8') as f:
            fcontent = f.read()
        if '// db16cyc' not in fcontent:
            continue
        new_fcontent, n_rep = re.subn(
            r'(\t// db16cyc \n)(?!\tFastGuest(?:SpinWait|Db16Cyc))',
            r'\g<1>\tFastGuestDb16Cyc();\n',
            fcontent,
        )
        if n_rep:
            with open(fpath, 'w', encoding='utf-8') as f:
                f.write(new_fcontent)
            db16_yield_total += n_rep
    if db16_yield_total:
        print(f"  Applied: ARM64 FastGuestDb16Cyc() yield at {db16_yield_total} remaining db16cyc sites")
    else:
        print("  Already applied: ARM64 FastGuestDb16Cyc() yield")

    # Pass 7 [P0]: Remove all redundant std::atomic_thread_fence(seq_cst) emitted strictly
    # for mfmsr/mtmsrd (verified 100% wrap hardware seq_cst lwarx/stwcx. CAS atomics;
    # never touches lwsync/sync/eieio).
    msr_fence_pattern = re.compile(
        r'(\t// (?:mfmsr|mtmsrd) [^\n]*\n)\tstd::atomic_thread_fence\(std::memory_order_seq_cst\);\n'
    )
    msr_fence_total = 0
    msr_fence_files = 0
    for fpath in sorted(glob.glob(os.path.join(gen_dir, 'dantes_inferno_recomp.*.cpp'))):
        with open(fpath, 'r', encoding='utf-8') as f:
            fcontent = f.read()
        if 'std::atomic_thread_fence(std::memory_order_seq_cst);' not in fcontent:
            continue
        new_fcontent, n_rep = msr_fence_pattern.subn(r'\1', fcontent)
        if n_rep:
            with open(fpath, 'w', encoding='utf-8') as f:
                f.write(new_fcontent)
            msr_fence_total += n_rep
            msr_fence_files += 1
    if msr_fence_total:
        print(f"  Applied: removed {msr_fence_total} redundant mfmsr/mtmsrd seq_cst fences across {msr_fence_files} files")
    else:
        print("  Already applied: redundant mfmsr/mtmsrd seq_cst fences removed")

    # Pass 7/8 [P1]: Use non-volatile REX_STACK_LOAD_U32/U64 and REX_STACK_STORE_U32/U64
    # ONLY inside __savegprlr_*/__restgprlr_*/__savefpr_*/__restfpr_*/__savevmx_*/__restvmx_*
    # AND switch all 236 save/rest helpers to DEFINE_REX_HOT_FUNC (no weak, no noinline)
    # so LLVM ThinLTO can inline them across TUs and fuse consecutive spills into ARM64 ldp/stp.
    save_rest_fn_pattern = re.compile(
        r'(DEFINE_REX_(?:HOT_)?FUNC\(__(?:save|rest)(?:gprlr|fpr|vmx)_\d+\) \{.*?\n\})',
        re.DOTALL,
    )
    save_rest_hot_pattern = re.compile(
        r'DEFINE_REX_FUNC\((__(?:save|rest)(?:gprlr|fpr|vmx)_\d+)\)'
    )
    stack_op_pattern = re.compile(r'\bREX_(LOAD|STORE)_U(32|64)\(')
    stack_ops_total = 0
    stack_fns_total = 0
    hot_save_rest_total = 0
    hot_save_rest_files = 0
    for fpath in sorted(glob.glob(os.path.join(gen_dir, 'dantes_inferno_recomp.*.cpp'))):
        with open(fpath, 'r', encoding='utf-8') as f:
            fcontent = f.read()
        if not save_rest_fn_pattern.search(fcontent):
            continue
        file_ops = 0
        file_fns = 0
        def repl_save_rest(m):
            nonlocal file_ops, file_fns
            body = m.group(1)
            new_body, n = stack_op_pattern.subn(r'REX_STACK_\1_U\2(', body)
            if n:
                file_ops += n
                file_fns += 1
            return new_body
        new_fcontent = save_rest_fn_pattern.sub(repl_save_rest, fcontent)
        new_fcontent, n_hot = save_rest_hot_pattern.subn(r'DEFINE_REX_HOT_FUNC(\1)', new_fcontent)
        if file_ops or n_hot:
            with open(fpath, 'w', encoding='utf-8') as f:
                f.write(new_fcontent)
            stack_ops_total += file_ops
            stack_fns_total += file_fns
            if n_hot:
                hot_save_rest_total += n_hot
                hot_save_rest_files += 1
    if stack_ops_total:
        print(f"  Applied: non-volatile REX_STACK_LOAD/STORE in {stack_fns_total} __save*/__rest* helpers ({stack_ops_total} ops)")
    else:
        print("  Already applied: non-volatile REX_STACK_LOAD/STORE in __save*/__rest* helpers")
    if hot_save_rest_total:
        print(f"  Applied: DEFINE_REX_HOT_FUNC on {hot_save_rest_total} __save*/__rest* helpers across {hot_save_rest_files} files")
    else:
        print("  Already applied: DEFINE_REX_HOT_FUNC on __save*/__rest* helpers")

    print("Generated code patches applied.")

if __name__ == '__main__':
    main()
