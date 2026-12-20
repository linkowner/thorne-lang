"""Compile and run benign language examples using the real CLI."""

import argparse
from pathlib import Path
import os
import subprocess
import tempfile
import textwrap


PROGRAMS = {
    "parentheses": (
        """
        func difference(int x, int y) int { return (x) - y; }
        func main() i32 { if difference(7, 2) != 5 { return 1; } return 0; }
        """,
        "",
    ),
    "generic_inference": (
        """
        func identity<T>(T value) T { return value; }
        func calculate() int { return 7; }
        func main() i32 {
            let count = calculate();
            if identity(count) != 7 { return 1; }
            if !identity(2 < count) { return 2; }
            return 0;
        }
        """,
        "",
    ),
    "narrow_types": (
        """
        struct Reading { int value; }
        func eight() i8 { return 8; }
        func sixteen() i16 { return 16; }
        func widen(i8 value) int { return value; }
        func total(int a, int b) int { return a + b; }
        func main() i32 {
            let i8 n = eight();
            let i16 w = sixteen();
            let Reading reading = Reading { value: n };
            let [int; 3] values = [n, 1, w];
            if total(widen(n), w) != 24 { return 1; }
            if reading.value != 8 { return 2; }
            if values[0] != 8 || values[2] != 16 { return 3; }
            return 0;
        }
        """,
        "",
    ),
    "references": (
        """
        func increment(&int value) { value += 1; }
        func read(const &int value) int { return value; }
        func main() i32 {
            let int value = 5;
            let &int alias = value;
            increment(alias);
            const int expected = 6;
            if read(expected) != value { return 1; }
            return 0;
        }
        """,
        "",
    ),
    "short_circuit": (
        """
        const bool present = true && true;
        func count(&int hits) bool { hits += 1; return true; }
        func exercise(bool active) int {
            let int hits = 0;
            if !active && count(hits) { return 7; }
            if active || count(hits) { }
            if active && (!active || count(hits)) { }
            return hits;
        }
        func main() i32 {
            if !present || exercise(true) != 1 { return 1; }
            return 0;
        }
        """,
        "",
    ),
    "switch_types": (
        """
        func label(i8 value) int {
            switch value {
                case -1 { return 7; }
                case 1 { return 5; }
                default { return 0; }
            }
        }
        func main() i32 { if label((i8)(-1)) != 7 { return 1; } return 0; }
        """,
        "",
    ),
    "array_index": (
        """
        func selected(int index) int {
            let [int; 3] values = [2, 4, 6];
            values[index] = values[index] + 1;
            return values[index];
        }
        func main() i32 { if selected(1) != 5 { return 1; } return 0; }
        """,
        "",
    ),
    "descending_range": (
        """
        func main() i32 {
            let int total = 0;
            for n in 3..0..-1 { total += n; }
            if total != 6 { return 1; }
            return 0;
        }
        """,
        "",
    ),

}


def run(args, cwd, stdin=""):
    result = subprocess.run(
        args, cwd=cwd, input=stdin, text=True, errors="replace", capture_output=True, timeout=30
    )
    if result.returncode:
        raise RuntimeError(
            f"{Path(args[0]).name} exited with {result.returncode}: "
            f"{result.stderr.strip()} {result.stdout.strip()}"
        )
    return result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    args = parser.parse_args()
    compiler = str(args.compiler.resolve(strict=True))
    failures = []
    with tempfile.TemporaryDirectory(prefix="thorne-smoke-") as directory:
        work = Path(directory)
        for name, (source, expected) in PROGRAMS.items():
            src = work / f"{name}.th"
            exe = work / (name + (".exe" if os.name == "nt" else ""))
            src.write_text(textwrap.dedent(source), encoding="utf-8")
            try:
                run([compiler, str(src), "-o", str(exe)], work)
                stdout = run([str(exe)], work)
                if name == "array_index":
                    ir = work / "array_index.ll"
                    run([compiler, str(src), "--emit-llvm", "-o", str(ir)], work)
                    assembly = ir.read_text(encoding="utf-8")
                    if "icmp ult i64" not in assembly or "call void @llvm.trap" not in assembly:
                        raise RuntimeError("expected an emitted bounds guard and trap")
                if stdout != expected:
                    raise RuntimeError(f"expected output {expected!r}, got {stdout!r}")
            except (RuntimeError, subprocess.TimeoutExpired) as error:
                failures.append(name)
                print(f"FAIL {name}: {error}")
            else:
                print(f"PASS {name}")
    if failures:
        raise SystemExit(f"{len(failures)} test(s) failed: {', '.join(failures)}")


if __name__ == "__main__":
    main()
