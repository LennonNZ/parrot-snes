#!/usr/bin/env python3
# Rename hot LakeSnes .text/.rodata to .time_critical.* so CPU/SPC/
# PPU/DSP run from SRAM; XIP cache left to PSRAM ROM/framebuffer.
# Idempotent (same trick as parrot-youtube/tools/oh264-to-ram.py).
import subprocess, sys, os
objcopy = sys.argv[1]
for obj in sys.argv[2:]:
    tmp = obj + ".ram"
    subprocess.run([objcopy,
                    "--rename-section", ".text=.time_critical.lakesnes",
                    "--rename-section", ".rodata=.time_critical.lakesnesro",
                    obj, tmp], check=True)
    os.replace(tmp, obj)
