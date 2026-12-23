#!/usr/bin/env python3
"""fps_check.py OUTDIR [--min-average FPS] [--min-slowest FPS]: the frame rates a test build's tour measured
(N64_AUTOPLAY_DO=fps, n64/src/autoplay.c), on each console of a run of n64/tools/link_test.sh (OUTDIR's host,
join1 and on), course by course: the average, the slowest second and the frames late. It fails (exit 1)
when a course's average or slowest second is under the minimum (by default 27 and 20 fps: close to the
30 a course runs at, and no second at 20 or under, every frame three vblanks), or a console didn't measure
every course it went to (it hung, faulted, or the run ended first)."""
import argparse
import pathlib
import re
import sys

NAMES = {4: "BBH", 5: "CCM", 6: "Castle", 7: "HMC", 8: "SSL", 9: "BOB", 10: "SL", 11: "WDW", 12: "JRB", 13: "THI",
         14: "TTC", 15: "RR", 16: "Grounds", 17: "BITDW", 18: "VCUTM", 19: "BITFS", 20: "SA", 21: "BITS", 22: "LLL",
         23: "DDD", 24: "WF", 26: "Courtyard", 27: "PSS", 28: "COTMC", 29: "TOTWC", 30: "Bowser 1", 31: "WMOTR",
         33: "Bowser 2", 34: "Bowser 3", 36: "TTM"}
# Flood's rounds (N64_AUTOPLAY_DO=flood), by their levels' places in its list
NAMES.update({101 + i: "F " + n for i, n in enumerate(
    "BOB WF CCM BITDW BBH HMC LLL2 SSL2 WDW TTM THI TTC BITS SL RR Grounds JRB LLL SSL BITFS COTMC VCUTM CCM2 PSS "
    "UP FCS CO AP MC CS Casino CTT".split())})
TO_COURSE = re.compile(r"^autoplay: to course level (\d+),")
FPS = re.compile(r"^autoplay: fps level (\d+): (\d+) frames, average ([\d.]+) fps, slowest second ([\d.]+) fps, "
                 r"(\d+)% late")
STOPPED = re.compile(r"^(HANG|FAULT|FATAL)", re.I)


def read(log):
    """The courses a console went to, its measurements by course, and why it stopped, if it did."""
    courses, results, stopped = [], {}, None
    for line in open(log, errors="replace"):
        m = TO_COURSE.match(line)
        if m:
            courses.append(int(m.group(1)))
        m = FPS.match(line)
        if m:
            level = int(m.group(1))
            results[level] = (float(m.group(3)), float(m.group(4)), int(m.group(5)))
        if STOPPED.match(line) and stopped is None:
            stopped = line.strip()
    return courses, results, stopped


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("outdir")
    parser.add_argument("--min-average", type=float, default=27.0)
    parser.add_argument("--min-slowest", type=float, default=20.0)
    args = parser.parse_args()
    consoles = sorted((p.parent.name, p) for p in pathlib.Path(args.outdir).glob("*/ares.log"))
    if not consoles:
        sys.exit(f"{args.outdir}: no consoles' logs")
    failures = []
    runs = {name: read(log) for name, log in consoles}
    courses = []
    for name, (went, _, _) in runs.items():
        courses += [c for c in went if c not in courses]
    print(f"average / slowest second fps (frames late), minimums {args.min_average} / {args.min_slowest}")
    print("course    " + "".join(f"{name:>22}" for name, _ in consoles))
    for level in courses:
        cells = []
        for name, _ in consoles:
            went, results, _ = runs[name]
            if level not in results:
                cells.append("-")
                if level in went:
                    failures.append(f"{name}: no measurement in {NAMES.get(level, level)}")
                continue
            average, slowest, late = results[level]
            bad = average < args.min_average or slowest < args.min_slowest
            cells.append(f"{'*' if bad else ''}{average:.1f} / {slowest:.1f} ({late}%)")
            if bad:
                failures.append(f"{name}: {NAMES.get(level, level)} {average:.1f} fps on average, "
                                f"{slowest:.1f} its slowest second")
        print(f"{NAMES.get(level, str(level)):9} " + "".join(f"{c:>22}" for c in cells))
    for name, (went, results, stopped) in runs.items():
        if stopped:
            failures.append(f"{name}: stopped: {stopped}")
        if not went:
            failures.append(f"{name}: went to no course")
    for f in failures:
        print("FAIL " + f)
    sys.exit(1 if failures else 0)


main()
