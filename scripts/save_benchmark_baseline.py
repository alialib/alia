"""Build the substrate benchmarks at every code placement and save them.

Build `alia_substrate_benchmark_placements` (the substrate benchmarks plus
their variants with other code layouts) in the hardened and unhardened
release configurations, and copy each configuration's executables into a
directory of their own (with their PDBs) under `build/benchmark_baselines`:

    build/benchmark_baselines/substrate-<label>-hardened/
    build/benchmark_baselines/substrate-<label>-unhardened/

The label defaults to the short hash of the commit that's checked out, with
`-dirty` added if the working tree has changes. `compare_benchmarks.py` takes
these directories in place of single executables.

Typical use, after committing a change:

    python scripts/save_benchmark_baseline.py

This is Windows-only, like the padded variants (which need MSVC).
"""

import argparse
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# configurations to build, with the name that each one's set is saved under
CONFIGS = {"Release": "hardened", "ReleaseUnhardened": "unhardened"}

TARGET = "alia_substrate_benchmark_placements"


def default_label():
    """Return the short hash of HEAD, with `-dirty` if the tree has changes."""

    def git(*args):
        return subprocess.run(
            ["git", *args], cwd=ROOT, capture_output=True, text=True, check=True
        ).stdout.strip()

    label = git("rev-parse", "--short=9", "HEAD")
    if git("status", "--porcelain", "--untracked-files=no"):
        label += "-dirty"
    return label


def build(config):
    """Build the benchmark variants in `config`, or exit if that fails."""
    print(f"building {TARGET} ({config})", file=sys.stderr)
    script = os.path.join(ROOT, "scripts", "build.bat")
    result = subprocess.run(["cmd", "/c", script, TARGET, config], cwd=ROOT)
    if result.returncode != 0:
        sys.exit(f"The {config} build failed.")


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--label",
        help="what to call the saved sets (default: the commit, as above)",
    )
    parser.add_argument(
        "--configs",
        nargs="+",
        choices=sorted(CONFIGS),
        default=list(CONFIGS),
        help="configurations to build and save (default: all of them)",
    )
    args = parser.parse_args()
    label = args.label or default_label()

    for config in args.configs:
        build(config)
        build_dir = os.path.join(ROOT, "build", config)
        executables = sorted(
            glob.glob(os.path.join(build_dir, "alia_substrate_benchmarks.exe"))
            + glob.glob(
                os.path.join(build_dir, "alia_substrate_benchmarks_placement*.exe")
            )
        )
        if len(executables) < 2:
            sys.exit(f"{build_dir} doesn't have the variants with other layouts.")
        destination = os.path.join(
            ROOT, "build", "benchmark_baselines", f"substrate-{label}-{CONFIGS[config]}"
        )
        if os.path.exists(destination):
            shutil.rmtree(destination)
        os.makedirs(destination)
        for executable in executables:
            shutil.copy2(executable, destination)
            # The PDBs come too, so that the saved builds can be disassembled
            # with their symbols.
            pdb = os.path.splitext(executable)[0] + ".pdb"
            if os.path.exists(pdb):
                shutil.copy2(pdb, destination)
        print(f"saved {len(executables)} executables in {destination}")


if __name__ == "__main__":
    main()
