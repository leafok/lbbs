#!/usr/bin/env python3
"""Aggregate gcov JSON output for src/*.c across all test objects and print a markdown table."""

import glob
import json
import os
import subprocess
import sys

ROOT = os.getcwd()
SRC_NAMES = {os.path.basename(p) for p in glob.glob(os.path.join(ROOT, "src", "*.c"))}

files = {}
for dirpath, _dirnames, filenames in os.walk(ROOT):
    for name in sorted(filenames):
        if not name.endswith(".gcda"):
            continue
        gcda = os.path.join(dirpath, name)
        gcno = gcda[:-5] + ".gcno"
        if not os.path.exists(gcno):
            continue
        proc = subprocess.run(
            ["gcov", "-j", "-t", "-b", "-c", "-o", dirpath, gcda],
            capture_output=True,
            text=True,
        )
        out = proc.stdout
        start = out.find("{")
        if start < 0:
            continue
        try:
            data = json.loads(out[start:])
        except json.JSONDecodeError:
            continue
        for entry in data.get("files", []):
            source = os.path.basename(entry.get("file", ""))
            if source not in SRC_NAMES:
                continue
            rec = files.setdefault(source, {"lines": {}, "branches": {}})
            for line in entry.get("lines", []):
                lineno = line["line_number"]
                rec["lines"][lineno] = rec["lines"].get(lineno, False) or line["count"] > 0
                brs = line.get("branches", [])
                if brs:
                    hits = rec["branches"].setdefault(lineno, [])
                    if len(hits) < len(brs):
                        hits.extend([False] * (len(brs) - len(hits)))
                    for i, branch in enumerate(brs):
                        if branch.get("count", 0) > 0:
                            hits[i] = True


def percent(hit, total):
    return (100.0 * hit / total) if total else 0.0


rows = []
total_lines = total_lines_hit = 0
total_branches = total_branches_hit = 0
for source in sorted(files):
    rec = files[source]
    line_total = len(rec["lines"])
    line_hit = sum(1 for v in rec["lines"].values() if v)
    br_total = sum(len(v) for v in rec["branches"].values())
    br_hit = sum(1 for v in rec["branches"].values() for x in v if x)
    total_lines += line_total
    total_lines_hit += line_hit
    total_branches += br_total
    total_branches_hit += br_hit
    rows.append((source, line_hit, line_total, br_hit, br_total))

print("| File | Lines | Line % | Branches | Branch % |")
print("| --- | ---: | ---: | ---: | ---: |")
for source, line_hit, line_total, br_hit, br_total in rows:
    print(
        "| src/%s | %d/%d | %.1f%% | %d/%d | %.1f%% |"
        % (source, line_hit, line_total, percent(line_hit, line_total),
           br_hit, br_total, percent(br_hit, br_total))
    )
print(
    "| **Total** | **%d/%d** | **%.1f%%** | **%d/%d** | **%.1f%%** |"
    % (total_lines_hit, total_lines, percent(total_lines_hit, total_lines),
       total_branches_hit, total_branches, percent(total_branches_hit, total_branches))
)

if not rows:
    print("No gcov data found", file=sys.stderr)
    sys.exit(1)
