"""Build the headless crates from an immutable upstream tree and the board patch."""

import hashlib
import os
import platform
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
BUILD = HERE.parents[1] / "build" / "compumulator"
UPSTREAM = "59842cab93571ad73a763165e5e730c0c946f928"
URL = "https://github.com/joakimeriksson/fm1-emu.git"


def binary(modern=False):
    override = os.getenv("COMPUMULATOR_MODERN" if modern else "COMPUMULATOR_LEGACY")
    if override:
        exe = Path(override).resolve(strict=True)
        BUILD.mkdir(parents=True, exist_ok=True)
        return exe
    if os.name == "nt":
        raise ValueError("Set COMPUMULATOR_LEGACY or COMPUMULATOR_MODERN to the matching native binary")
    import fcntl

    # Immutable build directories allow concurrent invocations and preserve the
    # binary of a run in progress if the board or frontend is edited meanwhile.
    BUILD.mkdir(parents=True, exist_ok=True)
    inputs = [
        HERE / "blackbox.patch",
        HERE / "Cargo.toml.in",
        HERE / "Cargo.lock",
        HERE / "pi32.patch",
        *sorted((HERE / "src").glob("*.rs")),
    ]
    digest = hashlib.sha256()
    if modern:
        digest.update(b"native-6000-v1")
    for path in inputs:
        digest.update(path.name.encode())
        digest.update(hashlib.sha256(path.read_bytes()).digest())
    tree = BUILD / f"{platform.system()}-{platform.machine()}-{UPSTREAM[:10]}-{digest.hexdigest()[:16]}"
    executable = tree / "target/release/compumulator"
    with (BUILD / "build.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if executable.is_file():
            return executable
        if not tree.exists():
            with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
                src = Path(tmp) / "src"
                subprocess.run(["git", "init", "-q", src], check=True)
                subprocess.run(
                    [
                        "git",
                        "-C",
                        src,
                        "fetch",
                        "-q",
                        "--depth=1",
                        os.environ.get("FM1_EMU_SRC", URL),
                        UPSTREAM,
                    ],
                    check=True,
                )
                subprocess.run(
                    [
                        "git",
                        "-C",
                        src,
                        "checkout",
                        "-q",
                        "FETCH_HEAD",
                        "--",
                        "crates/fm1-core",
                        "crates/fm1-isa",
                        "crates/fm1-soc",
                        "LICENSE",
                    ],
                    check=True,
                )
                for patch in (inputs[0], inputs[3]):
                    subprocess.run(["git", "-C", src, "apply", str(patch)], check=True)
                if modern:
                    # Compile an isolated XIP window for the native AC791N SPL.
                    soc = src / "crates/fm1-soc/src/lib.rs"
                    code = soc.read_text().replace("XIP_FLASH_OFFSET: usize = 0x4000;", "XIP_FLASH_OFFSET: usize = 0x6000;")
                    code = code.replace("[at + 24, 0x4000, XIP_BASE,", "[at + 24, XIP_FLASH_OFFSET as u32, XIP_BASE,")
                    if "XIP_FLASH_OFFSET: usize = 0x6000;" not in code or "at + 24, XIP_FLASH_OFFSET as u32" not in code:
                        raise ValueError("unexpected upstream SPL model")
                    soc.write_text(code)
                shutil.rmtree(src / ".git")
                shutil.copyfile(inputs[1], src / "Cargo.toml")
                shutil.copyfile(inputs[2], src / "Cargo.lock")
                shutil.copytree(HERE / "src", src / "src")
                src.rename(tree)
        subprocess.run(
            [
                "cargo",
                "build",
                "--locked",
                "--release",
                "--manifest-path",
                str(tree / "Cargo.toml"),
                "--target-dir",
                str(tree / "target"),
            ],
            check=True,
        )
    return executable
