"""Compare two builds of a benchmark executable.

Run executables A and B alternately (A, B, A, B, ...) for a number of rounds,
and print the median time of each benchmark for each, the ratio of B to A and
how much each one's runs varied. Alternating them spreads changes in the
machine's state (e.g., its temperature or other load) across both evenly.

The executables must print nanobench's CSV output (as Alia's benchmarks do).
Times are per unit of the benchmark's batch (e.g., per substrate use). Each
run happens in a temporary directory, so result files that the benchmarks
write don't clutter the working directory.

Typical use, to compare a change against a saved build from before it:

    python scripts/compare_benchmarks.py build/substrate_baseline.exe ^
        build/Release/alia_substrate_benchmarks.exe

As a rule of thumb, run the same executable as both A and B first. The
ratios that this gives show how much noise to expect on the machine.
"""

import argparse
import csv
import io
import os
import statistics
import subprocess
import sys
import tempfile


def run_benchmarks(executable):
    """Run `executable` once and return its time per unit for each benchmark,
    in nanoseconds, in the order that it ran them."""
    env = dict(os.environ)
    env.pop("ALIA_BENCHMARK_SMOKE", None)
    with tempfile.TemporaryDirectory() as directory:
        output = subprocess.run(
            [os.path.abspath(executable), os.path.join(directory, "results.json")],
            cwd=directory,
            env=env,
            capture_output=True,
            text=True,
            check=True,
        ).stdout
    lines = [line for line in output.splitlines() if line.startswith('"')]
    times = {}
    for row in csv.reader(io.StringIO("\n".join(lines)), delimiter=";"):
        if row[0] == "title":
            continue
        name, batch, elapsed = row[1], float(row[3]), float(row[4])
        times[name] = elapsed / batch * 1e9
    if not times:
        sys.exit(f"{executable} didn't print any benchmark results.")
    return times


def spread(values):
    """Return the range of `values` as a percentage of their median."""
    return (max(values) - min(values)) / statistics.median(values) * 100


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("a", help="the executable to compare against")
    parser.add_argument("b", help="the executable to compare")
    parser.add_argument(
        "--rounds",
        type=int,
        default=3,
        help="number of times to run each executable (default: 3)",
    )
    args = parser.parse_args()

    runs = {"a": [], "b": []}
    for round in range(args.rounds):
        for key, executable in (("a", args.a), ("b", args.b)):
            print(
                f"round {round + 1} of {args.rounds}: {executable}",
                file=sys.stderr,
            )
            runs[key].append(run_benchmarks(executable))

    names = [name for name in runs["a"][0] if name in runs["b"][0]]
    width = max(len("benchmark"), *(len(name) for name in names))
    print(
        f"{'benchmark':<{width}}  {'A (ns)':>9}  {'B (ns)':>9}  {'B/A':>6}"
        f"  {'A range':>7}  {'B range':>7}"
    )
    for name in names:
        a = [times[name] for times in runs["a"]]
        b = [times[name] for times in runs["b"]]
        a_median = statistics.median(a)
        b_median = statistics.median(b)
        print(
            f"{name:<{width}}  {a_median:9.2f}  {b_median:9.2f}"
            f"  {b_median / a_median:6.3f}"
            f"  {spread(a):6.1f}%  {spread(b):6.1f}%"
        )
    for key, executable in (("a", args.a), ("b", args.b)):
        other = runs["b" if key == "a" else "a"][0]
        missing = [name for name in runs[key][0] if name not in other]
        if missing:
            print(f"Only in {executable}: {', '.join(missing)}")


if __name__ == "__main__":
    main()
