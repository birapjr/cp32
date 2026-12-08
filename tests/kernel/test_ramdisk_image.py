"""Decode the generated boot image with the production RAM disk and verify every sector."""
import ctypes
from pathlib import Path
import random
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tools'))
from make_minix_demo import disk_checksum, pack_lz4

capacity = 65536
with tempfile.TemporaryDirectory() as name:
    work = Path(name)
    command = [sys.executable, str(root / 'tools/make_minix_demo.py'),
               '--image', str(work / 'disk.img'), '--header', str(work / 'minix-demo.h')]
    apps = ('hello', 'echo', 'cat', 'wc', 'ls', 'exec')
    for folder in (root / 'src/build-ram', root / 'src/build'):
        if all((folder / (app + '.elf')).is_file() for app in apps):
            for app in apps:
                command.extend(['--' + app, str(folder / (app + '.elf'))])
            break
    subprocess.run(command, check=True)
    libfile = work / 'ramdisk.so'
    subprocess.run(['cc', '-shared', '-fPIC', '-std=c99', '-Wall', '-Wextra', '-Werror',
                    '-I' + str(work), '-I' + str(root / 'src/kernel'),
                    str(root / 'src/kernel/ramdisk.c'), str(root / 'src/kernel/minix-demo.c'),
                    '-o', str(libfile)], check=True)
    disk = ctypes.CDLL(str(libfile))
    disk.cp32_ramdisk_restore_lz4.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_uint]
    disk.cp32_ramdisk_write_bytes.argtypes = [ctypes.c_uint, ctypes.c_char_p, ctypes.c_uint]
    disk.cp32_ramdisk_read.argtypes = [ctypes.c_uint, ctypes.c_void_p]

    def read_volume():
        sector = ctypes.create_string_buffer(512)
        volume = bytearray()
        for index in range(128):
            assert disk.cp32_ramdisk_read(index, sector) == 0
            volume.extend(sector.raw)
        return volume

    expected = (work / 'disk.img').read_bytes()
    assert len(expected) == disk.cp32_ramdisk_capacity() == capacity
    for _ in range(2):
        assert disk.cp32_ramdisk_write_bytes(0, b'Z' * capacity, capacity) == 0
        assert disk.cp32_minix_demo_init() == 0
        assert read_volume() == expected

    rng = random.Random(211)
    random_disk = bytes(rng.randrange(256) for _ in range(capacity))
    for sample in (bytes(capacity), bytes(range(256)) * 256, random_disk,
                   (b'A' + bytes(4) + b'B' + bytes(5) + b'C').ljust(capacity, b'\0')):
        block = pack_lz4(sample)
        assert disk.cp32_ramdisk_restore_lz4(block, len(block), disk_checksum(sample)) == 0
        assert read_volume() == sample

    damaged = pack_lz4(expected)
    # Truncated literals, missing/zero/forward offsets, length overruns, short
    # output, truncated final sequence, and a damaged but well-formed last literal.
    invalid = [b'', b'\xf0', b'\x30ab', b'\x10a\x01', b'\x10a\x00\x00',
               b'\x10a\x02\x00', b'\x1fa\x01\x00', b'\x1fa\x01\x00' + b'\xff' * 258,
               b'\xf0' + b'\xff' * 258, b'\x10x', damaged[:-1],
               damaged[:-1] + bytes([damaged[-1] ^ 1])]
    for block in invalid:
        assert disk.cp32_ramdisk_write_bytes(0, b'Z' * capacity, capacity) == 0
        assert disk.cp32_ramdisk_restore_lz4(block, len(block), disk_checksum(expected)) == -1
        assert read_volume() == bytes(capacity)
    assert disk.cp32_minix_demo_init() == 0 and read_volume() == expected
print('RAM boot disk: exact volume across reinitialization, bounded LZ4 and malformed images PASS')
