"""Compile the actual native journal methods with offline session/player stubs.

Run from a C++20 compiler environment. Nothing connects to the game or provider.
The Boost include directory must match the module's build configuration.
"""
from __future__ import annotations

import argparse
import ast
import json
from pathlib import Path
import re
import subprocess
import tempfile


def method(source: str, name: str) -> str:
    """Keep production code verbatim, ignoring braces in comments and strings."""
    declaration = re.search(rf"^    [^\n]*\b{re.escape(name)}\([^\n]*\)\n    \{{", source, re.M)
    if declaration is None:
        raise ValueError(f"Cannot locate native method: {name}")
    masked = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                    lambda match: " " * len(match.group()), source, flags=re.S)
    opening = declaration.end() - 1
    depth = 0
    for index in range(opening, len(source)):
        if masked[index] == "{":
            depth += 1
        elif masked[index] == "}":
            depth -= 1
            if depth == 0:
                return source[declaration.start():index + 1]
    raise ValueError(f"Unbalanced native method: {name}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--module-src", type=Path, default=Path(__file__).resolve().parents[1] / "src")
    parser.add_argument("--filters-source", type=Path, required=True,
                        help="harness/presence_acore/event_wait.py (parsed, never imported)")
    parser.add_argument("--boost-include", type=Path, required=True)
    parser.add_argument("--compiler", default="cl")
    args = parser.parse_args()
    source = (args.module_src / "PresenceBridge.cpp").read_text(encoding="utf-8")
    emitted = set(re.findall(r'(?:\?\s*|:\s*|"type",\s*)"(trade_[a-z_]+)"',
                            method(source, "RefreshTrade") + method(source, "CaptureTradeStatus")))
    assignments = ast.parse(args.filters_source.read_text(encoding="utf-8")).body
    filters = next(ast.literal_eval(node.value) for node in assignments
                   if isinstance(node, ast.Assign)
                   and any(isinstance(target, ast.Name) and target.id == "FILTERS" for target in node.targets))
    if emitted != filters["trade_change"] or len(emitted) != 9:
        raise AssertionError(f"Native trade emitters and trade_change disagree: {emitted!r}")
    template = Path(__file__).with_suffix(".cpp.in").read_text(encoding="utf-8")
    code = template.replace("// NATIVE_METHODS", "\n\n".join(method(source, name) for name in
                            ("JournalTypes", "JournalAppendLocked", "RecordEvent")))
    code = code.replace("// EMITTED_TRADE_TYPES", ", ".join(json.dumps(kind) for kind in sorted(emitted)))
    with tempfile.TemporaryDirectory(prefix="presence-trade-journal-") as temporary:
        directory = Path(temporary)
        cpp = directory / "trade-journal-regression.cpp"
        executable = directory / "trade-journal-regression.exe"
        cpp.write_text(code, encoding="utf-8", newline="\n")
        includes = [str(args.boost_include.resolve()), str(args.module_src.resolve())]
        if Path(args.compiler).stem.lower() == "cl":
            command = [args.compiler, "/nologo", "/std:c++20", "/EHsc", "/W4", "/WX",
                       *("/I" + include for include in includes), str(cpp), "/Fe:" + str(executable)]
        else:
            command = [args.compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror",
                       *("-I" + include for include in includes), str(cpp), "-o", str(executable), "-pthread"]
        subprocess.run(command, cwd=directory, check=True)
        subprocess.run([str(executable)], cwd=directory, check=True)


if __name__ == "__main__":
    main()
