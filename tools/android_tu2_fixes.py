"""Prepare only the TU2 translation units that need fixes, outside generated/."""
import re
import sys
from pathlib import Path


def patch(text):
    # VMX reads both source vectors before writing. The old scalar expansion
    # corrupts the second input when the VP6 decoder packs into the same register.
    def pack(m):
        out, a, b = m.group(1, 2, 3)
        if out not in (a, b):
            return m.group(0)
        def limited(reg):
            return (f"simde_mm_min_epu32(simde_mm_load_si128((simde__m128i*)ctx.{reg}.u32), "
                    "simde_mm_set1_epi32(0xFFFF))")
        return (m.group(0).splitlines()[0] + "\n\t"
                f"simde_mm_store_si128((simde__m128i*)ctx.{out}.u16, "
                f"simde_mm_packus_epi32({limited(b)}, {limited(a)}));")

    text = re.sub(r'// vpkuwus128 (v\d+),(v\d+),(v\d+)\n'
                  r'(?:\tctx\.\1\.u16\[\d\] = [^\n]+;\n){7}\tctx\.\1\.u16\[\d\] = [^\n]+;',
                  pack, text)
    # TU2 only. A lookup miss fell through to lhz/sth at guest address 0x14.
    # Clear the unretained key, leaving both reference counts untouched. A
    # missing key is not a valid delayed event, so use the caller's epilogue.
    if "loc_825AA8AC:" in text:
        where = "loc_825AA8AC:\n\t// lhz r10,20(r11)"
        if text.count(where) != 1:
            raise ValueError("Recheck TU2 reference acquisition after regeneration")
        text = text.replace(where, """loc_825AA8AC:
    if (!ctx.r11.u32) {
        REX_STORE_U32(ctx.r3.u32, 0);
        return;
    }
    // lhz r10,20(r11)""")
    if "ctx.lr = 0x8252BF5C;" in text:
        call = "ctx.lr = 0x8252BF5C;\n\tsub_825AA870(ctx, base);"
        if text.count(call) != 1 or 'loc_8252C008:' not in text:
            raise ValueError("Recheck TU2 delayed event call")
        # r10 holds the input key until a successful lookup. A zero input
        # already skips acquisition in the original and must remain valid.
        text = text.replace(call, call + """
    if (ctx.r10.u32 && !REX_LOAD_U32(ctx.r1.u32 + 116)) goto loc_8252C008;""")
    return text


def prepare(src, dest):
    dest.mkdir(parents=True, exist_ok=True)
    changes = []
    for path in sorted(src.glob("dantes_inferno_recomp.*.cpp")):
        raw = path.read_bytes()
        if not any(s in raw for s in (b'vpkuwus128 ', b'loc_825AA8AC:', b'ctx.lr = 0x8252BF5C;')):
            continue
        old = raw.decode('utf8').replace('\r\n', '\n')
        new = patch(old)
        if re.search(r'// vpkuwus128 (v\d+),(?:\1,v\d+|v\d+,\1)\n\s*ctx\.', new):
            raise ValueError("Unrecognized unsafe TU2 VP6 packing")
        if old != new:
            target = dest / path.name
            if not target.exists() or target.read_bytes() != new.encode():
                target.write_bytes(new.encode())
            changes.append(path.name)
    print(';'.join(changes))


if __name__ == '__main__':
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
