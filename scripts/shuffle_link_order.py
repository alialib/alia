"""Write a random function order for the MSVC linker.

Read the map file of a build (from the linker's /MAP option), and write the
public functions of Alia and its benchmarks in a random order, as a file for
the linker's /ORDER option. The same map and seed always give the same order.

The linker can't order functions with internal linkage (e.g., those in
anonymous namespaces), so it puts those after the ordered ones, in their usual
order. The functions of the C and C++ runtimes are left out, since those
aren't built to be ordered.

The substrate benchmarks' variants use this to lay out the same code in
different ways (see `alia_substrate_benchmark_placements` in CMakeLists.txt).

    python scripts/shuffle_link_order.py <map> <seed> <order file>
"""

import random
import re
import sys

# objects (or libraries) that the runtimes' functions come from
RUNTIME = re.compile(r"(MSVCRT|msvcprt|ucrt|vcruntime|libcmt|libcpmt)", re.I)

# a function in a map's list of symbols - e.g.,
# " 0001:00013630       ?use_field@...  0000000140014630 f   alia_core:substrate.cpp.obj"
FUNCTION = re.compile(r"\s*0001:[0-9a-fA-F]+\s+(\S+)\s+[0-9a-fA-F]+\s+f\s+(?:i\s+)?(\S+)$")


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    map_path, seed, order_path = sys.argv[1:]

    # The names are kept in the map's order (without duplicates), so that
    # the shuffle only depends on the seed.
    names = {}
    with open(map_path, encoding="utf-8", errors="replace") as map_file:
        for line in map_file:
            # The functions with internal linkage come after this.
            if line.strip() == "Static symbols":
                break
            match = FUNCTION.match(line)
            if match and not RUNTIME.match(match.group(2)):
                names[match.group(1)] = None
    names = list(names)
    if not names:
        sys.exit(f"{map_path} doesn't list any functions to order.")

    random.Random(int(seed)).shuffle(names)
    with open(order_path, "w", encoding="utf-8", newline="\n") as order_file:
        order_file.write("".join(name + "\n" for name in names))


if __name__ == "__main__":
    main()
