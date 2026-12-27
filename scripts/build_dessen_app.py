#!/usr/bin/env python3
"""Build a Dessen app folder (main.c + manifest.json) into an installable plugin.

    python3 scripts/build_dessen_app.py apps/numbers-home [--output build/plugins]

Copy the resulting folder to /plugins/ on the SD card. The RISC-V compiler is
the one PlatformIO installs for the ESP32-C3; set RISCV to use another prefix.
"""

import argparse
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

# An app's memory is its code and data plus this much stack.
STACK_BYTES = 4096
ROOT = Path(__file__).resolve().parent.parent
SDK = ROOT / "dessen" / "sdk"
FLAGS = (
    "-march=rv32im -mabi=ilp32 -Os -ffreestanding -nostdlib -mno-relax "
    "-fno-tree-loop-distribute-patterns -Wall -Wextra -Wl,--no-warn-rwx-segments "
    f"-Wl,--defsym=APP_STACK={STACK_BYTES}"
).split()


def toolchain_prefix() -> str:
    if prefix := os.environ.get("RISCV"):
        return prefix
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
    for folder in ("tools", "packages"):
        prefix = core / folder / "toolchain-riscv32-esp" / "bin" / "riscv32-esp-elf-"
        if Path(f"{prefix}gcc").exists():
            return str(prefix)
    raise SystemExit("No RISC-V compiler. Build the firmware once with `pio run -e default`, or set RISCV.")


def build(app: Path, output: Path) -> Path:
    prefix = toolchain_prefix()
    target = output / app.name
    target.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as work:
        elf = Path(work) / "app.elf"
        sources = [SDK / "crt0.S", SDK / "rt.c", app / "main.c"]
        subprocess.run([f"{prefix}gcc", *FLAGS, f"-I{SDK}", "-T", SDK / "app.ld", *sources, "-o", elf], check=True)
        subprocess.run([f"{prefix}objcopy", "-O", "binary", elf, target / "app.bin"], check=True)
    shutil.copy(app / "manifest.json", target)
    return target


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("app", type=Path)
    parser.add_argument("--output", type=Path, default=ROOT / "build" / "plugins")
    args = parser.parse_args()
    built = build(args.app.resolve(), args.output)
    memory = int.from_bytes((built / "app.bin").read_bytes()[4:8], "little")
    print(f"{built}: app.bin {(built / 'app.bin').stat().st_size} bytes, uses {memory} bytes of memory")
