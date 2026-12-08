"""Report on the open work items in docs/design/roadmap.md.

With no arguments, print the number of open items for each target and
category. With a target or category (e.g., `art:r1` or `probe`), list its open
items. With `--history`, show how the open items changed over the roadmap's
Git history (optionally for one target or category).

See "How to use this document" in the roadmap for the conventions that this
script parses. Older versions of the roadmap wrote items as checkboxes
(`- [ ]`), checked them off (`- [x]`) instead of deleting them, and used plain
bullets for notes. That format is still parsed (for `--history`), and checked
items count as closed.
"""

import argparse
import difflib
import re
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
ROADMAP_PATH = "docs/design/roadmap.md"
ROADMAP = REPO / ROADMAP_PATH

CATEGORIES = ["cleanup", "probe"]
TRIAGE_MARKERS = ["atomic", "discuss"]

CHECKBOX_RE = re.compile(r"^(\s*)- \[( |x|X)\] (.*)$")
BULLET_RE = re.compile(r"^(\s*)- (.*)$")
TARGET_DEF_RE = re.compile(r"^- `([a-z]+:[a-z0-9\-]+)` - ")
# A bracketed group that isn't the text of a Markdown link.
TAG_GROUP_RE = re.compile(r"\[([^\[\]]+)\](?!\()")
TAG_RE = re.compile(r"^(cleanup|probe|[a-z]+:[a-z0-9\-]+)$")
TRIAGE_RE = re.compile(r"\{(" + "|".join(TRIAGE_MARKERS) + r")\}")


@dataclass
class Item:
    indent: int
    checked: bool
    area: str
    line: int
    text: str
    parent: "Item | None" = None
    children: list = field(default_factory=list)
    own_tags: list = field(default_factory=list)
    triage: str | None = None

    def tags(self):
        item = self
        while item is not None:
            if item.own_tags:
                return item.own_tags
            item = item.parent
        return []

    def closed(self):
        item = self
        while item is not None:
            if item.checked:
                return True
            item = item.parent
        return False

    def plain_text(self):
        text = TAG_GROUP_RE.sub(
            lambda m: "" if is_tag_group(m.group(1)) else m.group(0), self.text
        )
        text = TRIAGE_RE.sub("", text)
        return " ".join(text.split())

    def key(self):
        # the item's identity across versions of the roadmap - Rewording an
        # item changes its key, so it counts as closing one item and adding
        # another.
        text = self.plain_text()
        if self.parent is not None:
            text = self.parent.key() + " > " + text
        return text

    def summary(self, width=90):
        text = self.plain_text()
        if self.parent is not None:
            text = self.parent.summary(40) + " > " + text
        if len(text) > width:
            text = text[: width - 3] + "..."
        return text


def is_tag_group(content):
    tokens = [t.strip() for t in content.split(",")]
    return all(TAG_RE.match(t) for t in tokens)


def match_item(line, legacy, in_areas):
    """Return (indent, checked, text) if `line` starts an item, else None."""
    if legacy:
        match = CHECKBOX_RE.match(line)
        if match:
            return len(match.group(1)), match.group(2) != " ", match.group(3)
    elif in_areas:
        match = BULLET_RE.match(line)
        if match:
            return len(match.group(1)), False, match.group(2)
    return None


def parse(text):
    lines = text.splitlines()
    # Versions that have checkboxes are in the older format, where only the
    # checkboxes are items. Otherwise, every bullet in an area (a section
    # after "Projects and targets") is an item.
    legacy = any(CHECKBOX_RE.match(line) for line in lines)

    targets = []
    items = []
    area = ""
    in_targets = False
    in_areas = False
    current = None
    stack = []

    for number, line in enumerate(lines, 1):
        if line.startswith("## "):
            area = line[3:].strip()
            in_areas = in_areas or in_targets
            in_targets = area == "Projects and targets"
            current = None
            stack = []
            continue

        if in_targets:
            match = TARGET_DEF_RE.match(line)
            if match:
                targets.append(match.group(1))
            continue

        match = match_item(line, legacy, in_areas)
        if match:
            indent, checked, item_text = match
            item = Item(
                indent=indent,
                checked=checked,
                area=area,
                line=number,
                text=item_text,
            )
            while stack and stack[-1].indent >= indent:
                stack.pop()
            if stack:
                item.parent = stack[-1]
                stack[-1].children.append(item)
            stack.append(item)
            items.append(item)
            current = item
            continue

        if not line.strip() or BULLET_RE.match(line):
            # A blank line or a bullet that isn't an item (a note, in the
            # older format) ends the item's text.
            current = None
            continue

        if current is not None and line.startswith(" " * (current.indent + 2)):
            current.text += " " + line.strip()
        else:
            current = None

    for item in items:
        for group in TAG_GROUP_RE.findall(item.text):
            if is_tag_group(group):
                item.own_tags.extend(t.strip() for t in group.split(","))
        triage = TRIAGE_RE.search(item.text)
        if triage:
            item.triage = triage.group(1)

    return targets, items


def open_leaves(items):
    return [item for item in items if not item.children and not item.closed()]


def print_summary(targets, items):
    work = open_leaves(items)
    known = set(targets) | set(CATEGORIES)

    print("Open items by target:")
    for name in targets + CATEGORIES:
        if name == CATEGORIES[0]:
            print("By category:")
        tagged = [i for i in work if name in i.tags()]
        print(f"  {name:28} {len(tagged):3}")

    uncategorized = [i for i in work if not i.tags()]
    untriaged = [i for i in work if i.triage is None]
    discuss = [i for i in work if i.triage == "discuss"]
    print()
    print(f"Open items: {len(work)}")
    print(f"  needing discussion: {len(discuss)}")
    print(f"  untriaged: {len(untriaged)}")
    print(f"  uncategorized: {len(uncategorized)}")

    unknown = sorted(
        {(t, i.line) for i in items for t in i.own_tags if t not in known}
    )
    if unknown:
        print()
        print("Unknown tags:")
        for tag, line in unknown:
            print(f"  {tag} (line {line})")


def print_items(title, selected):
    print(f"{title} ({len(selected)}):")
    area = None
    for item in selected:
        if item.area != area:
            area = item.area
            print(f"  {area}")
        marker = f" {{{item.triage}}}" if item.triage else ""
        print(f"    {item.line:4}: {item.summary()}{marker}")


def git(*args):
    return subprocess.run(
        ["git", "-C", str(REPO), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        check=True,
    ).stdout


def roadmap_versions():
    """Yield (label, date, subject, text) for each version of the roadmap."""
    log = git("log", "--reverse", "--format=%H %cs %s", "--", ROADMAP_PATH)
    last = None
    for line in log.splitlines():
        sha, date, subject = line.split(" ", 2)
        last = git("show", f"{sha}:{ROADMAP_PATH}")
        yield sha[:8], date, subject, last
    current = ROADMAP.read_text(encoding="utf-8")
    if current.replace("\r\n", "\n") != (last or "").replace("\r\n", "\n"):
        yield "(local)", "", "uncommitted changes", current


def print_history(tag, verbose):
    rows = []
    previous = None
    first = None
    for label, date, subject, text in roadmap_versions():
        _, items = parse(text)
        keys = {
            i.key(): i
            for i in open_leaves(items)
            if tag is None or tag in i.tags()
        }
        if first is None:
            first = set(keys)
        before = set(previous or {})
        added = sorted(set(keys) - before) if previous is not None else []
        closed = sorted(before - set(keys))
        reworded = match_rewordings(closed, added)
        for old, new in reworded:
            closed.remove(old)
            added.remove(new)
        rows.append((label, date, subject, len(keys), added, closed, reworded))
        previous = keys

    if not rows:
        print("The roadmap has no history.")
        return

    scope = f" for {tag}" if tag else ""
    print(f"Open items{scope} over the roadmap's history:")
    print("(Closed means checked off or removed. Reworded items are matched")
    print("by similarity, so some of those may really be closed and added.)")
    print()
    peak = max(r[3] for r in rows) or 1
    print(f"  {'commit':9} {'date':10} {'open':>5} {'+added':>7} "
          f"{'-closed':>8} {'~reworded':>10}  ")
    for label, date, subject, count, added, closed, reworded in rows:
        bar = "#" * round(40 * count / peak)
        print(f"  {label:9} {date:10} {count:5} {len(added):7} "
              f"{len(closed):8} {len(reworded):10}  {bar}")
        if verbose:
            print(f"      {subject}")
            for key in added:
                print(f"        + {shorten(key)}")
            for key in closed:
                print(f"        - {shorten(key)}")
            for old, new in reworded:
                print(f"        ~ {shorten(old)}")
                print(f"          -> {shorten(new)}")

    total_added = sum(len(r[4]) for r in rows)
    total_closed = sum(len(r[5]) for r in rows)
    print()
    print(f"Since {rows[0][1]}: {rows[0][3]} open at the start, "
          f"{total_added} added, {total_closed} closed, "
          f"{rows[-1][3]} open now.")


def match_rewordings(closed, added, threshold=0.6):
    """Pair closed items with added items that look like rewordings of them."""
    candidates = []
    for old in closed:
        for new in added:
            ratio = difflib.SequenceMatcher(None, old, new).ratio()
            if ratio >= threshold:
                candidates.append((ratio, old, new))
    pairs = []
    used_old, used_new = set(), set()
    for _, old, new in sorted(candidates, reverse=True):
        if old not in used_old and new not in used_new:
            pairs.append((old, new))
            used_old.add(old)
            used_new.add(new)
    return pairs


def shorten(text, width=100):
    return text if len(text) <= width else text[: width - 3] + "..."


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "tag", nargs="?", help="a target or category to restrict the report to"
    )
    parser.add_argument(
        "--discuss", action="store_true", help="list items that need discussion"
    )
    parser.add_argument(
        "--untriaged", action="store_true", help="list untriaged items"
    )
    parser.add_argument(
        "--uncategorized",
        action="store_true",
        help="list items with no target or category",
    )
    parser.add_argument(
        "--history",
        action="store_true",
        help="show how the open items changed over the roadmap's Git history",
    )
    parser.add_argument(
        "-v",
        "--verbose",
        action="store_true",
        help="with --history, list the items added and closed in each version",
    )
    args = parser.parse_args()

    targets, items = parse(ROADMAP.read_text(encoding="utf-8"))
    if args.tag and args.tag not in targets and args.tag not in CATEGORIES:
        print(f"Unknown target or category: {args.tag}", file=sys.stderr)
        print("Known: " + ", ".join(targets + CATEGORIES), file=sys.stderr)
        return 1

    if args.history:
        print_history(args.tag, args.verbose)
        return 0

    work = open_leaves(items)
    if args.tag:
        print_items(
            f"Open items for {args.tag}",
            [i for i in work if args.tag in i.tags()],
        )
    elif args.discuss:
        print_items("Open items needing discussion",
                    [i for i in work if i.triage == "discuss"])
    elif args.untriaged:
        print_items("Open untriaged items",
                    [i for i in work if i.triage is None])
    elif args.uncategorized:
        print_items("Open uncategorized items",
                    [i for i in work if not i.tags()])
    else:
        print_summary(targets, items)
    return 0


if __name__ == "__main__":
    sys.exit(main())
