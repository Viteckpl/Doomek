"""Builds the PC simulator: python simulator/build.py [diag]

Needs Python and the zig compiler (pip install ziglang). Builds for 32-bit Windows, because the engine checks structure sizes
that only hold with 32-bit pointers, as on the ESP32. The result is build/simulator.exe; `diag` adds bounds checks and readable
stack traces (build/simulator_diag.exe).
"""
import concurrent.futures as cf
import glob
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
COMP = os.path.join(HERE, "..", "firmware", "components")
OUT = os.path.join(HERE, "..", "build")
DIAG = "diag" in sys.argv
EXE = os.path.join(OUT, "simulator_diag.exe" if DIAG else "simulator.exe")
os.makedirs(OUT, exist_ok=True)

names = re.search(r"SRCS\s(.*?)\)", open(os.path.join(COMP, "prboom", "CMakeLists.txt"), encoding="utf-8").read(), re.S)[1]
sources = [os.path.join(COMP, "prboom", p) for p in re.findall(r"\S+\.c\b", names)]
sources += glob.glob(os.path.join(COMP, "prboom-wad-tables", "*.c")) + [os.path.join(COMP, "prboom-esp32-compat", "i_network.c")]
sources += glob.glob(os.path.join(COMP, "doomek", "*.c")) + glob.glob(os.path.join(HERE, "*.c"))
CC = [sys.executable, "-m", "ziglang", "cc", "-target", "x86-windows-gnu"]
FLAGS = ["-O2", "-std=gnu23", "-fwrapv", "-fno-strict-aliasing", "-fno-sanitize=all", "-msse2", "-mfpmath=sse", "-w", "-DDOOMEK_PC",
         "-DHAVE_CONFIG_H", "-D_USE_MATH_DEFINES", "-I" + os.path.join(HERE, "shim")]
FLAGS += ["-I" + os.path.join(COMP, k, "include") for k in ("prboom", "prboom-wad-tables", "prboom-esp32-compat", "doomek")]
FLAGS += ["-I" + os.path.join(COMP, "doomek")]
headers = max(os.path.getmtime(h) for k in (COMP, HERE) for e in ("h", "inl") for h in glob.glob(os.path.join(k, "**", "*." + e), recursive=True))


def compile_one(src):
    ours = os.path.basename(os.path.dirname(src)) in ("doomek", "simulator")
    flags = FLAGS
    if DIAG:                                # bounds checks only in our code, the engine would drown them in noise
        flags = [f for f in FLAGS if f not in ("-O2", "-fno-sanitize=all")] + ["-O1", "-g", "-gcodeview"]
        flags += ["-fsanitize=undefined,bounds"] if ours else ["-fno-sanitize=all"]
    obj = os.path.join(OUT, os.path.basename(src)[:-2] + (".d.o" if DIAG else ".o"))
    if os.path.exists(obj) and os.path.getmtime(obj) > max(os.path.getmtime(src), headers, os.path.getmtime(__file__)):
        return obj, 0, ""
    r = subprocess.run(CC + flags + ["-c", src, "-o", obj], capture_output=True, text=True, errors="replace")
    return obj, r.returncode, r.stderr


with cf.ThreadPoolExecutor(8) as pool:
    results = list(pool.map(compile_one, sources))
errors = [e for _, code, e in results if code]
if errors:
    print("\n".join(errors)[:3500])
    sys.exit(1)
r = subprocess.run(CC + (["-g", "-fsanitize=undefined"] if DIAG else ["-O2"]) + ["-o", EXE] + [o for o, _, _ in results] + ["-lm", "-ldbghelp"],
                   capture_output=True, text=True, errors="replace")
print(r.stderr[:3000] or "OK " + os.path.normpath(EXE))
sys.exit(r.returncode)
