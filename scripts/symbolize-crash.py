#!/usr/bin/env python3
"""Names the functions of a crash report made by Playtube's "It seems Playtube has crashed" dialog.

    python3 scripts/symbolize-crash.py REPORT.txt PLAYTUBE.elf

REPORT.txt: the issue's text (its "At 0x…" and "Stack 0x… 0x…" lines hold addresses relative to where the app was
loaded, which are the addresses of the executable). PLAYTUBE.elf: the unstripped executable of that very version
(build/ps4/playtube, kept at each release). Uses addr2line from the build's Docker image.
"""
import os
import re
import subprocess
import sys

IMAGE = "xfangfang/pacbrew:250221"


def addresses(text):
    found = []
    for label in ("At", "Stack"):
        for line in re.findall(r"^%s((?: 0x[0-9a-f]+)+)" % label, text, re.MULTILINE):
            found += [(label, value) for value in line.split()]
    return found


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], encoding="utf-8") as report:
        found = addresses(report.read())
    if not found:
        sys.exit("no \"At\" or \"Stack\" line with addresses in " + sys.argv[1])
    elf = os.path.abspath(sys.argv[2])
    command = ["docker", "run", "--rm", "-v", os.path.dirname(elf) + ":/elf:ro", IMAGE,
               "addr2line -f -C -e /elf/%s %s" % (os.path.basename(elf), " ".join(value for _, value in found))]
    lines = subprocess.run(command, capture_output=True, text=True, check=True).stdout.splitlines()
    # the image's entry point prints its shell's complaints and the command before the answers
    names = [line for line in lines if not line.startswith(("bash:", "addr2line "))]
    for index, (label, value) in enumerate(found):
        function = names[2 * index] if 2 * index < len(names) else "?"
        where = names[2 * index + 1] if 2 * index + 1 < len(names) else "?"
        print("%-5s %-12s %s  (%s)" % (label, value, function, where))


if __name__ == "__main__":
    main()
