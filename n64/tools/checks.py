#!/usr/bin/env python3
"""checks.py OUTDIR: the checks a test build's consoles logged (`autoplay: check WHAT: ok|FAIL (VALUE)`,
n64/src/autoplay.c) in a run of n64/tools/link_test.sh (OUTDIR's host, join1 and on), console by console, and
the values every console's must equal (`autoplay: same WHAT: VALUE`). It fails (exit 1) when a check failed,
the consoles' values differ, or a console didn't get through its checks (`autoplay: checks done`: it hung,
faulted, or the run ended first)."""
import pathlib
import re
import sys

CHECK = re.compile(r"^autoplay: check (.+): (ok|FAIL) \((-?\d+)\)")
SAME = re.compile(r"^autoplay: same (.+): (\S+)")
STOPPED = re.compile(r"^(HANG|FAULT|FATAL)", re.I)


def main():
    logs = sorted(pathlib.Path(sys.argv[1]).glob("*/ares.log"))
    if not logs:
        sys.exit(f"{sys.argv[1]}: no consoles' logs")
    failed = False
    same = {}  # name: {console: value}
    late = set()  # those that joined a game under way (relay.py's RELAY_LATE): not in the menus the others were
    for log in logs:
        name, done, stopped = log.parent.name, False, None
        for line in open(log, errors="replace"):
            m = CHECK.match(line)
            if m:
                print(f"{name:6} {m.group(2):4} {m.group(1)} ({m.group(3)})")
                failed |= m.group(2) == "FAIL"
            m = SAME.match(line)
            if m:
                same.setdefault(m.group(1), {})[name] = m.group(2)
            done |= line.startswith("autoplay: checks done")
            if line.startswith("autoplay: lobby: joined a game under way"):
                late.add(name)
            if STOPPED.match(line) and stopped is None:
                stopped = line.strip()
        if stopped:
            print(f"{name:6} FAIL stopped: {stopped}")
            failed = True
        if not done:
            print(f"{name:6} FAIL didn't get through its checks")
            failed = True
    for what, values in same.items():
        agree = len(set(values.values())) == 1 and len(values.keys() | late) == len(logs)
        print(f"{'all':6} {'ok' if agree else 'FAIL':4} same {what}: "
              + ", ".join(f"{n} {v}" for n, v in sorted(values.items())))
        failed |= not agree
    sys.exit(1 if failed else 0)


main()
