"""Run against the extracted release on macOS, with a temporary home and no brew on PATH."""
import re
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    package = Path(sys.argv[1]).resolve(strict=True)
    compiler = package / "bin/thc"
    for image in [compiler, *sorted(compiler.parent.glob("*.dylib"))]:
        assert image.resolve(strict=True).parent == compiler.parent, image
        subprocess.run(["/usr/bin/lipo", image, "-verify_arch", "arm64"], check=True)
        commands = subprocess.check_output(["/usr/bin/otool", "-arch", "arm64", "-l", image], text=True)
        match = re.search(r"cmd LC_BUILD_VERSION\b(?:(?!Load command).)*?\bminos ([0-9.]+)", commands, re.S)
        if not match:
            match = re.search(r"cmd LC_VERSION_MIN_MACOSX\b(?:(?!Load command).)*?\bversion ([0-9.]+)", commands, re.S)
        assert match, f"missing macOS deployment target: {image}"
        version = tuple(map(int, match[1].split(".")))
        assert (version + (0, 0))[:3] <= (15, 0, 0), (image, version)
        subprocess.run(["/usr/bin/codesign", "--verify", "--strict", image], check=True)
        for line in subprocess.check_output(["/usr/bin/otool", "-L", image], text=True).splitlines()[1:]:
            name = line.partition(" (compatibility version")[0].strip()
            if name.startswith(("/usr/lib/", "/System/Library/")):
                continue
            prefix = "@executable_path/"
            assert name.startswith(prefix), (image, name)
            library = (compiler.parent / name[len(prefix):]).resolve(strict=True)
            assert library.parent == compiler.parent, (image, library)

    with tempfile.TemporaryDirectory(prefix="thorne-installed-") as home:
        env = {"HOME": home, "PATH": "/usr/bin:/bin", "SHELL": "/bin/zsh", "TMPDIR": home}
        # Different cwd: the installer must resolve files relative to itself.
        subprocess.run(["/bin/bash", package / "install.sh"], cwd=home, env=env, check=True)
        exe = Path(home) / ".thorne/bin/thc"
        subprocess.run([exe, "--version"], env=env, cwd=home, check=True)
        source = Path(home) / "hello.th"
        source.write_text("func main() i32 { return 0; }\n")
        native = Path(home) / "hello"
        subprocess.run([exe, source, "-o", native], env=env, cwd=home, check=True)
        subprocess.run([native], env=env, cwd=home, check=True)
        subprocess.run([sys.executable, Path(__file__).with_name("lsp_smoke.py").resolve(), exe],
                       env=env, cwd=home, check=True)


if __name__ == "__main__":
    main()
