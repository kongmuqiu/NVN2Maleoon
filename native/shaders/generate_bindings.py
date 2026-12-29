"""Build synthetic, standalone descriptor probes as checked SPIR-V."""
from pathlib import Path
import struct
import subprocess
import tempfile

root = Path(__file__).resolve().parent
lines = ["// Rebuild with native/shaders/generate_bindings.py", "#pragma once", "#include <cstdint>"]
with tempfile.TemporaryDirectory() as tmp:
    for name in ("bindings.vert", "bindings.frag", "sampled.vert", "sampled.frag"):
        dst = Path(tmp)/"shader.spv"
        subprocess.run(["glslangValidator", "-V", "--target-env", "spirv1.0", "-o", str(dst), name],
                       cwd=root, check=True)
        subprocess.run(["spirv-val", "--target-env", "spv1.0", str(dst)], check=True)
        data = dst.read_bytes()
        words = struct.unpack("<%dI" % (len(data)//4), data)
        lines.append("static constexpr uint32_t "+name.replace(".", "_")+"[] = {")
        for i in range(0,len(words),8):
            lines.append("    "+"".join(f"0x{w:08x}u," for w in words[i:i+8]))
        lines.append("};")
(root/"bindings_spv.h").write_bytes(("\n".join(lines)+"\n").encode("ascii"))
