"""Regression cases for the ROM loader's address and byte checks."""
from pathlib import Path
import struct
import sys
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from check_image_layout import verify_payload


def esp_image(segments, entry=0x40370410):
    image = bytearray(24)
    image[0:2] = bytes([0xE9, len(segments)])
    struct.pack_into("<I", image, 4, entry)
    for address, data in segments:
        image.extend(struct.pack("<II", address, len(data)))
        image.extend(data)
    return bytes(image)


class LoaderLayout(unittest.TestCase):
    def test_adjacent_elf_ranges_may_be_loaded_together(self):
        elf = [(0x40370000, b"ab"), (0x40370002, b"cd"), (0x3FC90000, b"xyz")]
        verify_payload(esp_image([elf[2], (0x40370000, b"abcd")]), 0x40370410, elf)

    def test_rejects_bad_entry_address_payload_overlap_and_truncation(self):
        elf = [(0x40370000, b"abcd"), (0x3FC90000, b"xyz")]
        valid = esp_image(elf)
        for image in (esp_image(elf, entry=0), esp_image(elf[:1]), valid[:-1], valid[:26],
                      esp_image([elf[0], (0x3FC90001, b"xyz")]),
                      esp_image([elf[0], (0x3FC90000, b"xyX")]),
                      esp_image([elf[0], (0x40370003, b"d")])):
            with self.subTest(image=image), self.assertRaises(ValueError):
                verify_payload(image, 0x40370410, elf)


if __name__ == "__main__":
    unittest.main()
