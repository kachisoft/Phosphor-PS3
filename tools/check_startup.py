"""Check the allocator lock order in the exact stripped ELF used for signing."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("ppu_prefix")
parser.add_argument("build_dir", type=Path)
args = parser.parse_args()
names = subprocess.check_output(
    [args.ppu_prefix + "nm", args.build_dir / "phosphor.elf"], text=True
)
required = {"init_metalock", "__glob_file_init"}
symbols = {}
for line in names.splitlines():
    fields = line.split()
    if len(fields) == 3 and fields[2] in required:
        symbols[int(fields[0], 16)] = fields[2]

with tempfile.TemporaryDirectory() as directory:
    table = Path(directory) / "ctors.bin"
    subprocess.run([args.ppu_prefix + "objcopy", "-O", "binary", "-j", ".ctors",
                    args.build_dir / "phosphor-stripped.elf", table], check=True)
    words = [value for value, in struct.iter_unpack(">Q", table.read_bytes())]

order = [symbols[word] for word in reversed(words) if word in symbols]
if order != ["init_metalock", "__glob_file_init"]:
    raise SystemExit(f"Unsafe runtime constructor order: {order}")
print("Verified allocator lock initialization precedes filesystem initialization.")
