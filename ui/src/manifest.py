"""Build the ABI 1.1 NPM2 provider and matching exports from one verb table."""

from pathlib import Path
from struct import pack
import sys

PROVIDER = b"nopen.ui"
VERBS = {
    "bilesen": ("read_kind", ()),
    "deger": ("read_value", ()),
    "degeryaz": ("write_value", (1,)),
    "durum": ("read_state", ()),
    "durumyaz": ("write_state", (1,)),
    "grafikguncelle": ("append_sample", (1,)),
    "isiltiayarla": ("set_glow", (1, 1)),
    "izgaraayarla": ("set_grid", (1, 1)),
    "olaybekle": ("read_event", ()),
    "parcacikpatlat": ("start_burst", (1,)),
    "girdi": ("read_text", ()),
    "metinyaz": ("write_text", (5,)),
    "olay": ("read_event", ()),
    "tema": ("read_theme", ()),
    "temayaz": ("write_theme", (1,)),
}

directory = Path(sys.argv[1])
body = bytearray(PROVIDER)
lines = []
for index, (symbol, (callback, arguments)) in enumerate(sorted(VERBS.items())):
    name = symbol.encode("ascii")
    body += pack("<I", len(name)) + name + pack("<III", len(arguments), 0, 8)
    for kind in arguments:
        body += pack("<IIII", kind, 2, 0, 0)
    lines.append(f"    {{sizeof(np_export_v1), {index}, {callback}}},")

manifest = pack("<4sIII", b"NPM2", 16 + len(body), len(PROVIDER), len(VERBS)) + body
(directory / "nopen.ui.npm2").write_bytes(manifest)
byte_lines = [
    "    " + ", ".join(f"0x{byte:02x}" for byte in manifest[offset:offset + 12]) + ","
    for offset in range(0, len(manifest), 12)
]
(directory / "ui_manifest.h").write_text("\n".join([
    "/* Generated from manifest.py. */",
    "static const uint8_t manifest[] = {", *byte_lines, "};",
    "static const np_export_v1 exports[] = {", *lines, "};", "",
]), encoding="ascii")
