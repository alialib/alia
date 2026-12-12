"""Compare two builds of a benchmark executable.

Each side is either one executable or a directory of builds of the same code
with different code layouts (as `save_benchmark_baseline.py` saves them). Run
the executables of A and B alternately, and print the median time of each
benchmark for each side, an estimate of the ratio of B to A with a 95%
confidence interval, and how much each side varied. Alternating them spreads
changes in the machine's state (e.g., its temperature or other load) across
both evenly.

Where code and data happen to land in memory changes their speed by several
percent (and at unlucky layouts by far more), so a difference between two
single runs can come from layout alone. This samples layouts instead of
measuring one. Each run gets its own data layout (through
`ALIA_BENCHMARK_LAYOUT_SEED`, which benchmarks that don't support it ignore),
and with a directory, each executable has its own code layout. The runs of A
and B are paired, so that the Nth run of each gets the same seed.

The ratio is the Hodges-Lehmann estimate (the median of the ratios of every
time of B to every time of A), and its interval comes from the Mann-Whitney
test, so neither assumes that the times are normally distributed or is moved
much by one bad layout. A difference is marked as faster or slower when its
interval excludes 1. With several benchmarks, about one in twenty that didn't
change will be marked anyway, so a mark on a benchmark that the change
shouldn't affect is likely to be chance.

Since layouts matter more than the noise within a run, Alia's benchmarks keep
each run short (about half a second for the substrate's), and this runs each
executable several times. Comparing a set of ten with itself this way gives
95% intervals of about 0.5% for the substrate's steady-state scenarios and 4%
for creating and destroying the tree.

The executables must print nanobench's CSV output (as Alia's benchmarks do).
Times are per unit of the benchmark's batch (e.g., per substrate use). Each
run happens in a temporary directory, so result files that the benchmarks
write don't clutter the working directory.

Typical use, to compare the working tree against the last saved baseline:

    python scripts/save_benchmark_baseline.py --label current
    python scripts/compare_benchmarks.py ^
        build/benchmark_baselines/substrate-<commit>-hardened ^
        build/benchmark_baselines/substrate-current-hardened

As a rule of thumb, compare a side with itself first. That shows how much
noise to expect on the machine.
"""

import argparse
import csv
import glob
import io
import math
import os
import statistics
import subprocess
import sys
import tempfile
from functools import lru_cache


def run_benchmarks(executable, seed=None):
    """Run `executable` once and return its time per unit for each benchmark,
    in nanoseconds, in the order that it ran them. Give it `seed` as its data
    layout seed, if there is one."""
    env = dict(os.environ)
    env.pop("ALIA_BENCHMARK_SMOKE", None)
    env.pop("ALIA_BENCHMARK_LAYOUT_SEED", None)
    if seed is not None:
        env["ALIA_BENCHMARK_LAYOUT_SEED"] = str(seed)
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


def executables_of(path):
    """Return the executables that `path` names: itself, or the ones in it if
    it's a directory."""
    if not os.path.isdir(path):
        return [path]
    found = sorted(glob.glob(os.path.join(path, "*.exe")))
    if not found:
        sys.exit(f"{path} doesn't have any executables in it.")
    return found


@lru_cache(maxsize=None)
def u_counts(m, n):
    """Return the number of orderings of m values of one sample and n of
    another that give each value of the Mann-Whitney U statistic (the number
    of pairs in which the first sample's value is lower), indexed by U."""
    if m == 0 or n == 0:
        return (1,)
    # The largest value is either from the first sample (which adds n pairs)
    # or from the second (which adds none).
    with_first = u_counts(m - 1, n)
    with_second = u_counts(m, n - 1)
    counts = [0] * (m * n + 1)
    for u, count in enumerate(with_first):
        counts[u + n] += count
    for u, count in enumerate(with_second):
        counts[u] += count
    return tuple(counts)


def ratio_estimate(a, b, confidence=0.95):
    """Return the Hodges-Lehmann estimate of the ratio of `b` to `a` and the
    bounds of its confidence interval (or None for each bound, if there are
    too few values for one)."""
    differences = sorted(math.log(y) - math.log(x) for x in a for y in b)
    estimate = math.exp(statistics.median(differences))
    # Find the number of differences to cut from each end: the largest k for
    # which U < k has a probability of at most (1 - confidence) / 2.
    counts = u_counts(len(a), len(b))
    total = sum(counts)
    cumulative, k = 0, 0
    while k < len(counts) and (cumulative + counts[k]) / total <= (1 - confidence) / 2:
        cumulative += counts[k]
        k += 1
    if k == 0:
        return estimate, None, None
    return (
        estimate,
        math.exp(differences[k - 1]),
        math.exp(differences[len(differences) - k]),
    )


def spread(values):
    """Return the interquartile range of `values` as a percentage of their
    median."""
    if len(values) < 2:
        return None
    low, _, high = statistics.quantiles(values, n=4, method="inclusive")
    return (high - low) / statistics.median(values) * 100


def worst(values):
    """Return how much slower the slowest of `values` is than their median, as
    a percentage."""
    return (max(values) / statistics.median(values) - 1) * 100


def format_percentage(value):
    return "-" if value is None else f"{value:.1f}%"


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "a", help="the executable (or directory of them) to compare against"
    )
    parser.add_argument("b", help="the executable (or directory of them) to compare")
    parser.add_argument(
        "--rounds",
        type=int,
        help="number of times to run each executable (default: 10 if both"
        " sides are single executables, 3 otherwise)",
    )
    parser.add_argument(
        "--fixed-layout",
        action="store_true",
        help="leave the data layout alone instead of varying it",
    )
    args = parser.parse_args()

    sides = {"a": executables_of(args.a), "b": executables_of(args.b)}
    size = max(len(sides["a"]), len(sides["b"]))
    rounds = args.rounds or (10 if size == 1 else 3)
    order = []
    for round in range(rounds):
        for i in range(size):
            seed = None if args.fixed_layout else 1 + round * size + i
            for key in ("a", "b"):
                if i < len(sides[key]):
                    order.append((key, sides[key][i], seed))

    runs = {"a": [], "b": []}
    for step, (key, executable, seed) in enumerate(order):
        print(f"run {step + 1} of {len(order)}: {executable}", file=sys.stderr)
        runs[key].append(run_benchmarks(executable, seed))

    names = [name for name in runs["a"][0] if name in runs["b"][0]]
    width = max(len("benchmark"), *(len(name) for name in names))
    print(
        f"A: {len(runs['a'])} runs of {len(sides['a'])} executable(s),"
        f" B: {len(runs['b'])} runs of {len(sides['b'])} executable(s),"
        f" {'fixed' if args.fixed_layout else 'varied'} data layout"
    )
    print(
        f"{'benchmark':<{width}}  {'A (ns)':>8}  {'B (ns)':>8}  {'B/A':>5}"
        f"  {'95% interval':>13}  {'A IQR':>6}  {'B IQR':>6}"
        f"  {'A worst':>7}  {'B worst':>7}"
    )
    for name in names:
        a = [times[name] for times in runs["a"]]
        b = [times[name] for times in runs["b"]]
        estimate, low, high = ratio_estimate(a, b)
        if low is None:
            interval, verdict = "-", ""
        else:
            interval = f"{low:.3f}-{high:.3f}"
            verdict = "faster" if high < 1 else "slower" if low > 1 else ""
        print(
            f"{name:<{width}}  {statistics.median(a):8.2f}"
            f"  {statistics.median(b):8.2f}  {estimate:5.3f}  {interval:>13}"
            f"  {format_percentage(spread(a)):>6}"
            f"  {format_percentage(spread(b)):>6}"
            f"  {format_percentage(worst(a)):>7}"
            f"  {format_percentage(worst(b)):>7}  {verdict}"
        )
    print(
        "(IQR: interquartile range of the runs, worst: slowest run, both"
        " relative to the median)"
    )
    for key, other in (("a", "b"), ("b", "a")):
        missing = [name for name in runs[key][0] if name not in runs[other][0]]
        if missing:
            print(f"Only in {key.upper()}: {', '.join(missing)}")


if __name__ == "__main__":
    main()
