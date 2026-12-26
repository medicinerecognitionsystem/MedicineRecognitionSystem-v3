"""
Writes src/unicode_special.inc: the characters whose upper or title case is more
than one character in Python, and those that count as letters with a case for
str.title() although their category is not one of a letter with a case. Run it only to change the table.

    python tools/unicode_tables.py > src/unicode_special.inc
"""

import sys
import unicodedata

sys.stdout.reconfigure(newline="\n")


def table(name, convert):
    print(f"const std::unordered_map<char32_t, std::u32string> {name} = {{")
    for code in range(sys.maxunicode + 1):
        if 0xD800 <= code < 0xE000:
            continue
        changed = convert(chr(code))
        if len(changed) > 1:
            text = ", ".join(f"0x{ord(c):X}" for c in changed)
            print(f"    {{0x{code:X}, std::u32string{{{text}}}}},")
    print("};")


print("// Written by tools/unicode_tables.py. Do not edit.")
table("kUpper", str.upper)
table("kTitle", str.title)

print("const std::pair<char32_t, char32_t> kOtherCased[] = {")
start = None
for code in range(sys.maxunicode + 2):
    cased = (code <= sys.maxunicode and not 0xD800 <= code < 0xE000
             and unicodedata.category(chr(code)) not in ("Lu", "Ll", "Lt")
             and (chr(code) + "A").title()[-1] == "a")
    if cased and start is None:
        start = code
    elif not cased and start is not None:
        print(f"    {{0x{start:X}, 0x{code - 1:X}}},")
        start = None
print("};")
