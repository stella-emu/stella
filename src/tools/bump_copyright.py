#!/usr/bin/env python3
"""Update the year in Stella's copyright notices.

The old year is read from Copyright.txt, and replaced in every file tracked by
git.  The third-party code in src/lib has notices of its own (some even with the
same years), so only Stella's own notices are changed there.

Notices that don't start with 1995 are listed in SPECIAL_CASES.
"""

import datetime
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
LIB = "src/lib/"
NOTICE = re.compile(rb"^Copyright \(c\) 1995-(\d{4}) by Bradford", re.MULTILINE)

# Notices in another form: (file, regex with the text before and after the year
# as groups).  Any year matches, in case one was missed before
SPECIAL_CASES = (
    ("debian/copyright", rb"(2010-)\d{4}( Stephen Kitt)"),
)

USAGE = """\
bump_copyright.py [year]

Change Stella's copyright notices to '1995-<year>'; the default is this year."""


def tracked_files():
    result = subprocess.run(["git", "-C", str(REPO), "ls-files", "-z"],
                            capture_output=True, text=True, check=True)
    return [f for f in result.stdout.split("\0") if f]


def main(argv):
    if len(argv) > 1 or (argv and not re.fullmatch(r"\d{4}", argv[0])):
        print(USAGE)
        return 0 if argv[0] in ("-help", "--help", "-h") else 1

    new = argv[0] if argv else str(datetime.date.today().year)
    match = NOTICE.search((REPO / "Copyright.txt").read_bytes())
    if not match:
        print("ERROR: no copyright year found in Copyright.txt")
        return 1
    old = match[1].decode()

    old_years, new_years = f"1995-{old}".encode(), f"1995-{new}".encode()
    changed = set()
    for name in tracked_files():
        path = REPO / name
        if path.is_symlink() or not path.is_file():
            continue
        suffix = b" by Bradford" if name.startswith(LIB) else b""
        # Bytes, so that line endings and encodings are left alone
        data = path.read_bytes()
        updated = data.replace(old_years + suffix, new_years + suffix)
        if updated != data:
            path.write_bytes(updated)
            changed.add(name)

    status = 0
    for name, pattern in SPECIAL_CASES:
        path = REPO / name
        data = path.read_bytes() if path.is_file() else b""
        updated, count = re.subn(pattern, rb"\g<1>" + new.encode() + rb"\g<2>", data)
        if count == 0:
            print(f"ERROR: special case not found in {name}; update SPECIAL_CASES")
            status = 1
        elif updated != data:
            path.write_bytes(updated)
            changed.add(name)

    if changed:
        print(f"Updated to {new}: {len(changed)} file(s) changed")
    else:
        print(f"Already at {new}")
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
