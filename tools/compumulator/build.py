"""Build the headless crates from an immutable upstream tree and the board patch."""

import fcntl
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


def binary():
    # Immutable build directories allow concurrent invocations and preserve the
    # binary of a run in progress if the board or frontend is edited meanwhile.
    BUILD.mkdir(parents=True, exist_ok=True)
    inputs = [
        HERE / "blackbox.patch",
        HERE / "Cargo.toml.in",
        HERE / "Cargo.lock",
        *sorted((HERE / "src").glob("*.rs")),
    ]
    digest = hashlib.sha256()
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
                subprocess.run(["git", "-C", src, "apply", str(inputs[0])], check=True)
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
