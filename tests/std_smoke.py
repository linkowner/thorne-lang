"""Normal-use tests for the shipped standard library. Pass the built thc path."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

repo = Path(__file__).resolve().parents[1]
thc = Path(sys.argv[1]).resolve()

def check(root, name, source, expected="", stdin=""):
    path = root / (name + ".th")
    path.write_text(source, encoding="utf-8")
    exe = root / (name + (".exe" if os.name == "nt" else ""))
    subprocess.run([str(thc), str(path), "-o", str(exe)], cwd=repo, check=True, timeout=60)
    p = subprocess.run([str(exe)], cwd=root, input=stdin, text=True,
                       capture_output=True, check=True, timeout=10)
    if p.stdout != expected:
        raise AssertionError(f"{name}: {p.stdout!r} != {expected!r}")

with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    check(root, "io", """load io;
func main() i32 {
    let str line = io::input();
    io::println(line);
    return 0;
}""", "hello\n", "hello")
    check(root, "files", """load fs;
func main() i32 {
    if !fs::write_text("sample.txt", "hello") { return 1; }
    if fs::size("sample.txt") != 5 { return 2; }
    if fs::read_text("sample.txt") != "hello" { return 3; }
    if !fs::remove_file("sample.txt") { return 4; }
    return 0;
}""")
    check(root, "clock", """load time;
func main() i32 {
    let int start = time::now_ms();
    if start < 0 { return 1; }
    time::sleep_ms(50);
    if time::now_ms() <= start { return 2; }
    return 0;
}""")
    check(root, "list", """load list;
func main() i32 {
    let List<int> xs;
    xs.reserve(1);
    xs.push(10);
    xs.push(20);
    xs.set(1, 21);
    if xs.get(0) != 10 { return 1; }
    if xs.last() != 21 { return 2; }
    if xs.remove_at(0) != 10 { return 3; }
    if xs.first() != 21 { return 4; }
    if xs.pop() != 21 { return 5; }
    if !xs.is_empty() { return 6; }
    xs.free();
    return 0;
}""")
print("Standard library smoke tests passed")
