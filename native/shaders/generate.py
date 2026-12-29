"""Rebuild only the embedded pair from the two original GLSL files."""
from pathlib import Path
import struct
import subprocess
import sys

base = Path(__file__).resolve().parent
work = Path(sys.argv[1]).resolve()
work.mkdir(parents=True, exist_ok=True)
src = base.parent / "nx_mln_adapter.cpp"
start = "// BEGIN GENERATED PAIR"
end = "// END GENERATED PAIR"
lines = [start]
for stage in ("vert", "frag"):
    binary = work / f"{stage}.spv"
    subprocess.run(["glslangValidator", "-V", "-g0", "--target-env", "vulkan1.0", "-o",
                    str(binary), f"adapter.{stage}"], check=True, cwd=base)
    subprocess.run(["spirv-val", "--target-env", "vulkan1.0", str(binary)], check=True)
    data = binary.read_bytes()
    words = struct.unpack(f"<{len(data)//4}I", data)
    lines.append(f"static constexpr uint32_t {stage}[] = {{")
    for k in range(0, len(words), 8):
        lines.append("    " + "".join(f"0x{w:08x}u," for w in words[k:k+8]))
    lines.append("};")
lines.append(end)
old = src.read_text()
a, b = old.index(start), old.index(end) + len(end)
src.write_bytes((old[:a] + "\n".join(lines) + old[b:]).encode("utf-8"))
