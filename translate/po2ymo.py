"""Compile this project's singular gettext strings to the tray app's YMO format."""
import ast
from pathlib import Path
import struct
import sys

def compile_po(source):
    entries = {}
    fields = {}
    key = None
    fuzzy = False
    for line in [*source.splitlines(), ""]:
        if not line.strip():
            if fields.get("msgid") and fields.get("msgstr") and not fuzzy:
                value = 2166136261
                for byte in fields["msgid"].encode("utf-16-le"):
                    value = ((value ^ byte) * 16777619) & 0xffffffff
                if value in entries:
                    raise ValueError("Duplicate translation hash")
                entries[value] = (fields["msgstr"] + "\0").encode("utf-16-le")
            fields, key, fuzzy = {}, None, False
        elif line.startswith("#"):
            fuzzy |= line.startswith("#,") and "fuzzy" in line
        elif line.startswith('"') and key:
            fields[key] += ast.literal_eval(line)
        else:
            key, text = line.split(" ", 1)
            if key not in ("msgid", "msgstr"):
                raise ValueError("Unsupported translation field " + key)
            fields[key] = ast.literal_eval(text)
    table = bytearray(struct.pack("<H", len(entries)))
    offset = 2 + 6 * len(entries)
    for value, data in entries.items():
        table.extend(struct.pack("<IH", value, offset))
        offset += len(data)
    return table + b"".join(entries.values())

if __name__ == "__main__":
    Path(sys.argv[2]).write_bytes(compile_po(Path(sys.argv[1]).read_text(encoding="utf-8-sig")))
