"""Public CLI regression checks for native, text IR and module-scoped builds."""
import concurrent.futures
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    thc = Path(sys.argv[1]).resolve(strict=True)
    opt = os.getenv("THORNE_LLVM_OPT")
    with tempfile.TemporaryDirectory(prefix="thorne-driver-") as tmp:
        base = Path(tmp)
        # With private object files these two independent links share no build artifacts.
        def compile_one(value):
            folder = base / str(value)
            folder.mkdir()
            (folder / "main.th").write_text(f"func main() i32 {{ return {value}; }}\n")
            exe = folder / ("app.exe" if os.name == "nt" else "app")
            subprocess.run([thc, "main.th", "-o", exe], cwd=folder, check=True)
            assert subprocess.run([exe], cwd=folder).returncode == value

        with concurrent.futures.ThreadPoolExecutor(2) as pool:
            list(pool.map(compile_one, [2, 7]))

        (base / "leaf.th").write_text("func marker() int { return 7; }\n")
        (base / "branch.th").write_text('load "leaf.th";\n')
        (base / "main.th").write_text('load "branch.th";\nfunc call() int { return marker(); }\n')
        def ir(*sources, good):
            out = base / "module.ll"
            if out.exists():
                out.unlink()
            cmd = subprocess.run([thc, *sources, "--emit-llvm", "-o", out], cwd=base,
                                 capture_output=True, text=True)
            assert (cmd.returncode == 0) == good, (cmd.args, cmd.stderr)
            assert out.exists() == good
            if good:
                content = out.read_text()
                assert "target datalayout =" in content and "target triple =" in content
                if opt:
                    subprocess.run([opt, "-passes=verify", "-disable-output", out], check=True)

        ir("main.th", good=True)  # transitive import is still visible
        (base / "main.th").write_text("func call() int { return marker(); }\n")
        ir("leaf.th", "main.th", good=False)  # unrelated input is not an implicit import
        ir("main.th", "leaf.th", good=False)


if __name__ == "__main__":
    main()
