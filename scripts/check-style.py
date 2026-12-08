#!/usr/bin/env python3
"""Check owned C/C++ formatting and header guards without modifying files."""

import argparse
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check-headers", action="store_true")
    parser.add_argument("--compiler", default="c++")
    parser.add_argument("--dependency-include", action="append", default=[])
    args = parser.parse_args()
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    formatter = shutil.which("clang-format")
    if formatter is None:
        parser.error("clang-format is required for this developer check")
    files = []
    for directory in ("include", "libs", "apps", "tests", "adapters", "experiments"):
        for current, children, names in os.walk(os.path.join(root, directory)):
            children[:] = [name for name in children if name != "build"]
            for name in names:
                source = os.path.join(current, name)
                relative = os.path.relpath(source, root)
                # Published C ABI headers are byte-preserved SDK inputs.
                if relative == "adapters/log-cpp/include/rtc_log_adapter.h":
                    continue
                if name.endswith((".h", ".cpp", ".cc", ".c")):
                    files.append(source)

    def check(source):
        with open(source, encoding="utf-8") as stream:
            content = stream.read()
        failures = []
        formatted = subprocess.run(
            [formatter, source], check=True, capture_output=True, text=True
        ).stdout
        if formatted != content:
            failures.append("format differs from .clang-format")
        for pattern, reason in (
            (r"^\s*#\s*include\s*<(filesystem|ratio|cfenv|fenv.h)>",
             "forbidden standard header"),
            (r"^\s*using\s+namespace\b", "using namespace directive"),
            (r"^\s*#\s*pragma\s+once\b", "use a project header guard"),
        ):
            if re.search(pattern, content, re.MULTILINE):
                failures.append(reason)
        if source.endswith(".h"):
            guard = re.search(r"^#ifndef ([A-Z][A-Z0-9_]*_H_)$", content,
                              re.MULTILINE)
            if not guard or ("#define " + guard[1]) not in content:
                failures.append("missing project header guard")
        return [(os.path.relpath(source, root), reason) for reason in failures]

    failures = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as executor:
        for result in executor.map(check, sorted(files)):
            failures.extend(result)
    for source, reason in failures:
        print(f"FAIL {source}: {reason}", file=sys.stderr)
    if failures:
        return 1
    print(f"PASS: formatting, guards and forbidden constructs ({len(files)} files)")

    if args.check_headers:
        includes = ["include", "tests/unit", "experiments/interop/include"]
        command = [args.compiler, "-std=c++17", "-x", "c++", "-fsyntax-only"]
        command += ["-I" + os.path.join(root, entry) for entry in includes]
        command += ["-I" + entry for entry in args.dependency_include]
        # SDK-private header requires M146's C++20/ARM64 compile profile.
        # Its qualified target test includes it twice; never fake SDK macros
        # in the portable host header check.
        sdk_headers = {os.path.join(root, "libs/media/output_only_device.h")}
        headers = [entry for entry in files if entry.endswith(".h")
                   and entry not in sdk_headers]
        for source in sorted(headers):
            # Including twice also checks that the guard actually works.
            unit = f'#include "{source}"\n#include "{source}"\n'
            subprocess.run(command + ["-"], input=unit, text=True, check=True)
        print(f"PASS: standalone and repeated inclusion ({len(headers)} headers)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
