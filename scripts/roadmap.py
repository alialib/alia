"""Report progress on the work items in docs/design/roadmap.md.

With no arguments, print a progress summary for each target and category.
With a target or category (e.g., `art:r1` or `probe`), list its open items.
See "How to use this document" in the roadmap for the conventions that this
script parses.
"""

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROADMAP = Path(__file__).resolve().parent.parent / "docs" / "design" / "roadmap.md"

CATEGORIES = ["cleanup", "probe"]
TRIAGE_MARKERS = ["atomic", "discuss"]

ITEM_RE = re.compile(r"^(\s*)- \[( |x|X)\] (.*)$")
BULLET_RE = re.compile(r"^\s*- ")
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

    def done(self):
        item = self
        while item is not None:
            if item.checked:
                return True
            item = item.parent
        return False

    def summary(self, width=90):
        text = TAG_GROUP_RE.sub(
            lambda m: "" if is_tag_group(m.group(1)) else m.group(0), self.text
        )
        text = TRIAGE_RE.sub("", text)
        text = " ".join(text.split())
        if self.parent is not None:
            text = self.parent.summary(40) + " > " + text
        if len(text) > width:
            text = text[: width - 3] + "..."
        return text


def is_tag_group(content):
    tokens = [t.strip() for t in content.split(",")]
    return all(TAG_RE.match(t) for t in tokens)


def parse(path):
    targets = []
    items = []
    area = ""
    in_targets = False
    current = None
    stack = []

    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if line.startswith("## "):
            area = line[3:].strip()
            in_targets = area == "Projects and targets"
            current = None
            stack = []
            continue

        if in_targets:
            match = TARGET_DEF_RE.match(line)
            if match:
                targets.append(match.group(1))
            continue

        match = ITEM_RE.match(line)
        if match:
            indent = len(match.group(1))
            item = Item(
                indent=indent,
                checked=match.group(2) != " ",
                area=area,
                line=number,
                text=match.group(3),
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
            # A blank line or a plain bullet (a note) ends the item's text.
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


def leaves(items):
    return [item for item in items if not item.children]


def print_summary(targets, items):
    work = leaves(items)
    known = set(targets) | set(CATEGORIES)

    print("Targets:")
    for name in targets + CATEGORIES:
        if name == CATEGORIES[0]:
            print("Categories:")
        tagged = [i for i in work if name in i.tags()]
        done = sum(1 for i in tagged if i.done())
        print(f"  {name:28} {done:3}/{len(tagged):<3}")

    open_work = [i for i in work if not i.done()]
    uncategorized = [i for i in open_work if not i.tags()]
    untriaged = [i for i in open_work if i.triage is None]
    discuss = [i for i in open_work if i.triage == "discuss"]
    print()
    print(f"Open items: {len(open_work)}")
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


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "tag", nargs="?", help="a target or category whose open items to list"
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
        "--done", action="store_true", help="list completed items instead of open ones"
    )
    args = parser.parse_args()

    targets, items = parse(ROADMAP)
    work = [i for i in leaves(items) if i.done() == args.done]
    state = "Completed" if args.done else "Open"

    if args.tag:
        if args.tag not in targets and args.tag not in CATEGORIES:
            print(f"Unknown target or category: {args.tag}", file=sys.stderr)
            print("Known: " + ", ".join(targets + CATEGORIES), file=sys.stderr)
            return 1
        print_items(
            f"{state} items for {args.tag}",
            [i for i in work if args.tag in i.tags()],
        )
    elif args.discuss:
        print_items(f"{state} items needing discussion",
                    [i for i in work if i.triage == "discuss"])
    elif args.untriaged:
        print_items(f"{state} untriaged items",
                    [i for i in work if i.triage is None])
    elif args.uncategorized:
        print_items(f"{state} uncategorized items",
                    [i for i in work if not i.tags()])
    else:
        print_summary(targets, items)
    return 0


if __name__ == "__main__":
    sys.exit(main())
