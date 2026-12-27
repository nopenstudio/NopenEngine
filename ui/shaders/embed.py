"""Emit aligned Vulkan shader words from glslang's SPIR-V output."""

from pathlib import Path
from struct import iter_unpack
import sys

target, *shaders = map(Path, sys.argv[1:])
with target.open("w", encoding="ascii") as output:
    output.write("#include <stdint.h>\n")
    for name, path in zip(("nui_vert_spv", "nui_frag_spv", "nui_shape_vert_spv", "nui_shape_frag_spv", "nui_glass_frag_spv"), shaders, strict=True):
        output.write(f"static const uint32_t {name}[] = {{\n")
        words = [f"0x{word:08x}u" for (word,) in iter_unpack("<I", path.read_bytes())]
        for start in range(0, len(words), 8):
            output.write("    " + ", ".join(words[start:start + 8]) + ",\n")
        output.write("};\n")
