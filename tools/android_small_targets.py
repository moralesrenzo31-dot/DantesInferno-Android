"""Build-local Android adjustments for fractional native targets.

Keep the SDK tree intact and verify the expected translation sites at configure
time. This only changes the native translator linked into the Android app.
"""
from pathlib import Path
import sys


def patch(name, code):
    def replace(a, b):
        nonlocal code
        if code.count(a) != 1:
            raise ValueError(f"{name}: unexpected SDK at {a[:90]}")
        code = code.replace(a, b)

    if name == "spirv_translator.cpp":
        # vPos is zero-based, whereas Vulkan coordinates sample pixel centres.
        # Map centres back into the guest coordinate space before applying
        # the Xenos face sign bit. The normal 1x translation stays unchanged.
        for axis in ("x", "y"):
            v = "param_gen_" + axis
            marker = f"    if (draw_resolution_scale_{axis}_ > 1) {{\n      {v} ="
            replace(marker, f"""    if (::dantes::android_scale::active < 1.0f) {{
      const float inv = 1.0f / ::dantes::android_scale::active;
      {v} = builder_->createNoContractionBinOp(
          spv::OpFAdd, type_float_,
          builder_->createNoContractionBinOp(spv::OpFMul, type_float_, {v},
                                             builder_->makeFloatConstant(inv)),
          builder_->makeFloatConstant((inv - 1.0f) * 0.5f));
    }} else if (draw_resolution_scale_{axis}_ > 1) {{
      {v} =""")
    elif name == "spirv_translator_fetch.cpp":
        # Reuse the SDK's per-fetch resolve bit. Only resolved surfaces need
        # adjusted sample weights and tap offsets. Asset textures stay at 1x.
        marker = "    uint32_t revert_resolution_scale_axes ="
        replace(marker, """    const float di_scale = ::dantes::android_scale::active;
    uint32_t revert_resolution_scale_axes = di_scale < 1.0f ? 3u :""")
        for axis in ("x", "y"):
            scale = f"float(draw_resolution_scale_{axis}_)"
            for prefix in ("", "1.0f / "):
                replace(f"builder_->makeFloatConstant({prefix}{scale})",
                        f"builder_->makeFloatConstant({prefix}(di_scale < 1.0f ? di_scale : {scale}))")
    else:
        raise ValueError(name)
    return '#include "renderer/android_render_scale.h"\n' + code


if __name__ == "__main__":
    src, dst = map(Path, sys.argv[1:])
    dst.mkdir(parents=True, exist_ok=True)
    for name in ("spirv_translator.cpp", "spirv_translator_fetch.cpp"):
        result = patch(name, (src / name).read_text(encoding="utf-8")).encode("utf-8")
        out = dst / name
        if not out.exists() or out.read_bytes() != result:
            out.write_bytes(result)
