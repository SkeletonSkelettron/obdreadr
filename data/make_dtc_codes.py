"""Writes data/dtc_codes.tsv from the dtc-database SQLite file.

Source: https://github.com/Wal33D/dtc-database (MIT, see
data/dtc_codes_LICENSE.txt), data/dtc_codes.db at commit
04c43d72e7db7197658b6f72fe582c5076d9eee8.

Usage: python data/make_dtc_codes.py <dtc_codes.db>

Each line is "CODE<TAB>MAKE<TAB>DESCRIPTION", MAKE empty for the generic
SAE J2012 definitions. The list's "OTHER" rows (no make given) are left out,
and so are its few generic rows in the makers' ranges, since a definition of
unknown origin would be guessed at for any car.
"""

import os
import re
import sqlite3
import sys


def main():
    con = sqlite3.connect(sys.argv[1])
    rows = con.execute(
        "SELECT code, manufacturer, description FROM dtc_definitions "
        "WHERE locale = 'en' AND manufacturer != 'OTHER' ORDER BY code, manufacturer")
    lines = []
    for code, make, text in rows:
        code = code.strip().upper()
        if not re.fullmatch(r"[PBCU][0-3][0-9A-F]{3}", code):
            continue
        text = " ".join(text.split())
        if not text:
            continue
        # A "generic" definition in a maker's range (P1xxx, P30-P33xx,
        # B1/B2, C1/C2, U1/U2) is some maker's meaning without its name.
        if make == "GENERIC" and re.match(r"P1|P3[0-3]|[BCU][12]", code):
            continue
        lines.append("%s\t%s\t%s\n" % (code, "" if make == "GENERIC" else make, text))
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "dtc_codes.tsv")
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.writelines(lines)
    print(len(lines), "definitions written to", out)


if __name__ == "__main__":
    main()
