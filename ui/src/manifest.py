"""Build the ABI 1.1 NPM2 provider and matching exports from one verb table."""

from hashlib import sha256
from pathlib import Path
from struct import pack
import sys

VERBS = {
    "bileşen": ("read_kind", ()),
    "değer": ("read_value", ()),
    "değer yaz": ("write_value", (1,)),
    "durum": ("read_state", ()),
    "durum yaz": ("write_state", (1,)),
    "örnek ekle": ("append_sample", (1,)),
    "ışıltı": ("set_glow", (1, 1)),
    "ızgara": ("set_grid", (1, 1)),
    "olay bekle": ("read_event", ()),
    "parçacık": ("start_burst", (1,)),
    "girdi": ("read_text", ()),
    "metin": ("write_text", (5,)),
    "olay": ("read_event", ()),
    "tema": ("read_theme", ()),
    "tema yaz": ("write_theme", (1,)),
}

TREE_VERBS = {
    "düğüm": ("record_node", (7,)),
    "olay": ("event_id", ()),
    "girdi": ("input_text", (1,)),
    "ekle": ("append_row", (1, 5)),
    "temizle": ("clear_node", (1,)),
    "yenile": ("refresh_node", (1,)),
    "adlı girdi": ("input_named", (5,)),
    "adlı ekle": ("append_named", (5, 5)),
    "adlı temizle": ("clear_named", (5,)),
}


def write_manifest(provider, verbs, header, seal_path=None):
    body = bytearray(provider)
    lines = []
    for index, (symbol, (callback, arguments)) in enumerate(sorted(verbs.items(), key=lambda item: item[0].encode("utf-8"))):
        name = symbol.encode("utf-8")
        body += pack("<I", len(name)) + name + pack("<III", len(arguments), 0, 8)
        for kind in arguments:
            body += pack("<IIII", kind, 2, 0, 0)
        lines.append(f"    {{sizeof(np_export_v1), {index}, {callback}}},")

    manifest = pack("<4sIII", b"NPM2", 16 + len(body), len(provider), len(verbs)) + body
    if seal_path is not None:
        seal = seal_path.read_text(encoding="ascii").split()[0]
        if sha256(manifest).hexdigest() != seal:
            raise SystemExit("nopen.ui NPM2 v2 seal mismatch")
    (directory / (provider.decode("ascii") + ".npm2")).write_bytes(manifest)
    byte_lines = [
        "    " + ", ".join(f"0x{byte:02x}" for byte in manifest[offset:offset + 12]) + ","
        for offset in range(0, len(manifest), 12)
    ]
    (directory / header).write_text("\n".join([
        "/* Generated from manifest.py. */",
        "static const uint8_t manifest[] = {", *byte_lines, "};",
        "static const np_export_v1 exports[] = {", *lines, "};", "",
    ]), encoding="ascii")


directory = Path(sys.argv[1])
write_manifest(b"nopen.ui", VERBS, "ui_manifest.h", Path(__file__).with_name("nopen.ui-v2.sha256"))
write_manifest(b"nopen.ui.tree", TREE_VERBS, "document_manifest.h")
