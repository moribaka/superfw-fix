"""导出固件区菜单、启动模板及现有字库的菜单字形。"""
import os
from pathlib import Path
import re
import struct
import subprocess


ROOT = Path(__file__).resolve().parents[1]
ARM = os.environ.get("CROSS_COMPILE", "arm-none-eabi-")


def unpack(pattern, data, offset):
    return struct.unpack_from("<" + pattern, data, offset)


def menu_fonts():
    sets = (ROOT / "src/fonts/menu_font_chars.h").read_text()
    chars = [list(map(int, row.split(","))) if row else [] for row in re.findall(r"chars_\w+\[\] = \{([0-9,]*)\}", sets)]
    font = (ROOT / "res/fonts-ext.pack").read_bytes()
    nblocks = font[3]
    blocks = [unpack("4I", font, 8 + 16 * i) for i in range(nblocks)]
    start = 8 + nblocks * 16

    def glyph(code):
        for first, last, flags, offset in blocks:
            if not first <= code <= last:
                continue
            index = code - first
            base = start + offset
            if flags & 0x80000000:
                cho, jung, jong = index // 588, index // 28 % 21, index % 28 - 1
                choice = (0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 2, 2, 1, 4, 5, 5, 5, 4, 1, 2, 0)[jung]
                if jong >= 0 and choice < 3:
                    choice += 3
                parts = [1 + cho * 6 + choice, 115 + jung * 3 + (2 if jong == 3 else int(jong >= 0))]
                if jong >= 0:
                    parts.append(178 + jong)
                cols = [0] * 16
                for part in parts:
                    cols = [a | b for a, b in zip(cols, unpack("16H", font, base + 32 * part))]
                return 16, cols
            if flags & 1:
                return 16, unpack("16H", font, base + index * 32)
            entry, = unpack("H", font, base + 2 * index)
            width = 1 + (entry >> 13)
            return width | 0x100, (*unpack(f"{width}H", font, base + (last - first + 1 + (entry & 8191)) * 2),
                                   *([0] * (16 - width)))
        return None

    assert len(chars) == 14
    result = bytearray(4 * len(chars))
    for i, charset in enumerate(chars):
        entries = []
        for code in charset:
            data = glyph(code)
            if data:
                width, columns = data
                entries.append(struct.pack("<18H", code, width, *columns))
        struct.pack_into("<I", result, 4 * i, len(result))
        result.extend(struct.pack("<II", 0x00014346 | len(entries) << 24, 8 + 36 * len(entries)))
        result.extend(b"".join(entries))
    (ROOT / "ingame.resident.fonts").write_bytes(result)
    return unpack(f"{len(chars)}I", result, 0)


def main():
    constants = []
    for kind in ("full", "compact"):
        base = "ingame.resident." + kind
        elf = base + ".elf"
        dump = subprocess.check_output([ARM + "nm", "-n", elf], cwd=ROOT, text=True)
        sy = {w[2]: int(w[0], 16) for line in dump.splitlines() if len(w := line.split()) == 3}
        for sections, target in (([".text", ".rodata", ".iwram"], ".flash"),
                                 ([".ingame_menu_start", ".data"], ".stage")):
            subprocess.run([ARM + "objcopy", "-O", "binary", *[arg for s in sections for arg in ("-j", s)],
                            elf, base + target], cwd=ROOT, check=True)
        stage = (ROOT / (base + ".stage")).read_bytes()
        assert len(stage) == sy["__BINARY_SIZE__"]
        for label, value in {
            "SIZE": len(stage),
            "RESERVE": unpack("I", stage, 64)[0],
            "NOR_EXIT": sy["nor_exit_bridge"] - 0x02000000,
            "LAYOUT": sy["scatter_layout"] - 0x02000000,
            "BORROWED": sy["scatter_borrowed"] - 0x02000000,
            "MAP": sy["game_nor_map"] - 0x02000000,
        }.items():
            constants.append(f"#define RESIDENT_{kind.upper()}_{label} {value}u\n")
    fonts = menu_fonts()
    constants.append("#define RESIDENT_FONT_OFFSETS {" + ", ".join(map(str, fonts)) + "}\n")
    (ROOT / "src/menu_resident_offsets.h").write_text("".join(constants))


if __name__ == "__main__":
    main()
