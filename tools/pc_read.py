#!/usr/bin/env python3
"""What of the PC game's code our source was read against, and what is left.

progress/pc/<binary>.csv says how each PC function compares with the Xbox's. progress/pc/read.csv
says who read our own source against it: the function, the pull requests that did, and the verdict:

  as ours       ours does what the PC does
  fixed         ours differed and was written the PC's way
  port:         ours differs on purpose; the note in reviewed.csv or docs/findings.md says why
  not compared  opened, and left undecided

Usage:
  tools/pc_read.py                          the counts, and the largest unread classes
  tools/pc_read.py --top 40 engine ctgame   more classes, of these binaries only
  tools/pc_read.py --unread AActor engine   the unread functions of one class
  tools/pc_read.py --add 104 "as ours" engine:1043fb30 engine:10562040-10563740
  tools/pc_read.py --check                  read.csv is sorted, and every row is in the ledger
  tools/pc_read.py --merge [OURS THEIRS]    settle a conflict in read.csv, or join two copies of it

--add takes the pull request's number, the verdict and the functions, and keeps the file sorted.
A row that is there already gets the new number after the old ones, and keeps `fixed` if it had it.

--merge writes the union of both sides, whether they stand in read.csv between git's conflict markers
or are given as two files: one row for each function, with the pull requests of both and the higher
verdict. It then does what --check does.
"""

import argparse
import collections
import csv
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import srcindex  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
PC = ROOT / "progress/pc"
READ = PC / "read.csv"
CACHE = ROOT / "build/pc_read_index.json"  # srcindex's result, which takes half a minute to make
COLUMNS = ["binary", "address", "name", "pr", "verdict"]
VERDICTS = ["not compared", "as ours", "port:", "fixed"]  # a later one outranks the ones before it
# the binaries whose rows are paired with the Xbox's; the drivers are `replaced` as a whole
PAIRED = ["engine", "ctgame", "core", "xinterface", "ipdrv", "xgame", "gameplay", "ctmarkers"]

# Karma's own library inside engine.dll, from its first function to its last
KARMA = ("10592380", "10625fff")
LIBRARY = "Karma's library"
TEMPLATE = re.compile(r"T(Array|ArrayNoInit|TransArray|LazyArray|Map|MultiMap|MapBase|List|DoubleLinkedList)\b")


def source_index():
    """srcindex.index(), kept in build/ until a source file is added, removed or changed."""
    files = [p for p in sorted(ROOT.glob("src/**/*")) if p.suffix in (".h", ".cpp", ".c", ".inl")]
    stamp = [[str(p.relative_to(ROOT)), p.stat().st_mtime_ns] for p in files + [ROOT / "tools/srcindex.py"]]
    if CACHE.exists():
        old = json.loads(CACHE.read_text())
        if old["stamp"] == stamp:
            return old["index"]
    index = srcindex.index()
    CACHE.parent.mkdir(exist_ok=True)
    CACHE.write_text(json.dumps({"stamp": stamp, "index": index}))
    return index


def key(name):
    """A ledger name without its parameters, its template arguments and `virtual` or `static`."""
    name = re.sub(r"^((virtual|static) )+", "", name.strip())
    name = re.sub(r" \((compiler generated|ghidra text)\)$", "", name)
    m = re.match(r"(.*?operator\s*(?:\(\)|[^\s(]+(?: \w+)?)|[^(]*)", srcindex.strip_templates(name))
    return m.group(1).strip()


def made(row, source):
    """Whether the compiler or a macro made this function, so that there is nothing to read."""
    name, k = row["name"], key(row["name"])
    cls, _, fn = k.rpartition("::")
    if "destructor" in name or "compiler generated" in name or "??_" in name or "InternalConstructor" in name:
        return True
    if fn.startswith("~") or fn and fn == cls.rpartition("::")[2]:
        return True
    if fn in ("StaticClass", "StaticPackageName", "operator new", "operatornew") or TEMPLATE.match(k):
        return True
    if name.startswith("FUN_"):
        # IMPLEMENT_CLASS's constructor of a class object names the class and is always about this long
        if row["how"].startswith("string") and 100 <= int(row["size"]) <= 150:
            return True
        return bool(re.search(r"constructor|destructor|TArray|TMap|template", row["how"]))
    # an event's wrapper, which our headers have under the name with `event` before it
    return bool(cls) and source.get(f"{cls}::event{fn}") == "h" and source.get(k) != "cpp"


def group(binary, row):
    """What the unread functions are listed under: the class, or a kind of free function."""
    if binary == "engine" and KARMA[0] <= row["address"] <= KARMA[1] and "FRoQ" not in row["name"]:
        return LIBRARY
    k = key(row["name"])
    cls = k.rpartition("::")[0]
    if cls:
        return cls
    if k.startswith("FUN_"):
        return "(no name)"
    if binary == "engine" and re.match(r"K[A-Z]", k):
        return "(Karma in the engine)"
    if k.startswith("operator"):
        return "(operators)"
    return "(free functions)"


def ledger(binary):
    with open(PC / f"{binary}.csv", newline="") as f:
        return list(csv.DictReader(f))


def code(binary, source):
    """The rows that are code of the game: `same`, `changed`, and `inline` where ours has a body."""
    out = []
    for r in ledger(binary):
        if r["status"] in ("same", "changed"):
            if not made(r, source):
                out.append(r)
        elif r["status"] == "inline" and source.get(key(r["name"])) and not made(r, source):
            out.append(r)
    return out


def load():
    with open(READ, newline="") as f:
        return {(r["binary"], r["address"]): r for r in csv.DictReader(f)}


def join(rows, row):
    """Adds a row, or puts its pull requests and its verdict to the function's row that is there."""
    old = rows.setdefault((row["binary"], row["address"]), row)
    if old is not row:
        old["pr"] = " ".join(dict.fromkeys(old["pr"].split() + row["pr"].split()))
        old["verdict"] = max(old["verdict"], row["verdict"], key=VERDICTS.index)


def save(rows):
    with open(READ, "w", newline="") as f:
        w = csv.DictWriter(f, COLUMNS, lineterminator="\n")
        w.writeheader()
        w.writerows(rows[k] for k in sorted(rows))


def add(pr, verdict, functions):
    if verdict not in VERDICTS:
        sys.exit(f"the verdict is one of: {', '.join(VERDICTS)}")
    pr, rows, books, n = "#" + pr.lstrip("#"), load(), {}, 0
    for spec in functions:
        binary, _, span = spec.partition(":")
        first, _, last = span.lower().replace("0x", "").partition("-")
        if binary not in books:
            books[binary] = {r["address"]: r["name"] for r in ledger(binary)}
        found = [a for a in books[binary] if first <= a <= (last or first)]
        if not found:
            sys.exit(f"{spec}: not in progress/pc/{binary}.csv")
        for a in found:
            n += 1
            join(rows, dict(zip(COLUMNS, (binary, a, books[binary][a], pr, verdict))))
    save(rows)
    print(f"{n} functions, {len(rows)} rows")


def side(path):
    """The lines of a read.csv, both sides of its conflicts among them, without git's markers."""
    lines, base = [], False
    for line in path.read_text().splitlines():
        if line.startswith(("<<<<<<<", "|||||||", "=======", ">>>>>>>")):
            base = line.startswith("|||||||")  # with merge.conflictStyle diff3, the common ancestor
        elif not base and line != ",".join(COLUMNS):
            lines.append(line)
    return lines


def merge(paths):
    rows, before = {}, 0
    for row in csv.DictReader([line for p in paths for line in side(p)], COLUMNS):
        # a restkey or a missing column is a line cut in two
        if None in row or None in row.values() or row["verdict"] not in VERDICTS:
            sys.exit(f"a line that is no row: {row}")
        before += 1
        join(rows, row)
    save(rows)
    print(f"{before} rows joined to {len(rows)}")
    return check()


def check():
    with open(READ, newline="") as f:
        rows = list(csv.DictReader(f))
    names, bad = {}, []
    for i, r in enumerate(rows):
        at = f"read.csv:{i + 2}: {r['binary']} {r['address']}"
        if r["binary"] not in names:
            path = PC / f"{r['binary']}.csv"
            names[r["binary"]] = {x["address"]: x["name"] for x in ledger(r["binary"])} if path.exists() else {}
        if names[r["binary"]].get(r["address"]) != r["name"]:
            bad.append(f"{at}: the ledger has no such function under this name")
        if r["verdict"] not in VERDICTS or not re.fullmatch(r"#\d+( #\d+)*", r["pr"]):
            bad.append(f"{at}: a verdict or pull request that does not read")
        if i and (rows[i - 1]["binary"], rows[i - 1]["address"]) >= (r["binary"], r["address"]):
            bad.append(f"{at}: out of order, or twice")
    print("\n".join(bad) or f"{len(rows)} rows, all in the ledger")
    return bool(bad)


def report(binaries, top, unread):
    source, rows = source_index(), load()
    # "not compared" is not a reading
    read = {k for k, r in rows.items() if r["verdict"] != VERDICTS[0]}
    counts, left, alone = [], {}, []

    def count(name, b, game):
        done = [r for r in game if (b, r["address"]) in read]
        rest = [r for r in game if (b, r["address"]) not in read]
        fixed = sum(rows[b, r["address"]]["verdict"] == "fixed" for r in done)
        counts.append((name, len(game), len(done), fixed, len(rest), sum(int(r["size"]) for r in rest)))
        return rest

    for b in binaries:
        game = code(b, source)
        lib = [r for r in game if group(b, r) == LIBRARY]
        left[b] = count(b, b, [r for r in game if group(b, r) != LIBRARY])
        if lib:
            left[b] += count(f"{b}: {LIBRARY}", b, lib)
            only = [r for r in ledger(b) if r["status"] == "library" and group(b, r) == LIBRARY]
            alone.append((b, len(only), sum((b, r["address"]) in read for r in only)))
    if unread:
        for b in binaries:
            for r in left[b]:
                if group(b, r) == unread:
                    print(f"{b}:{r['address']} {r['size']:>6} {r['status']:<8} {r['name']}")
        return
    print("| Binary | Code of the game | Read | of them fixed | Unread | Unread bytes |")
    print("|---|---:|---:|---:|---:|---:|")
    for b, n, done, fixed, un, size in counts:
        print(f"| {b} | {n:,} | {done:,} | {fixed:,} | {un:,} | {size:,} |")
    for b, n, seen in alone:
        print(f"\nNot in the counts: {n:,} functions of {LIBRARY} in {b}.dll that the Xbox's has not, {seen:,} of them read.")
    for b in binaries:
        groups = collections.defaultdict(list)
        for r in left[b]:
            groups[group(b, r)].append(int(r["size"]))
        groups.pop(LIBRARY, None)
        if not groups:
            continue
        print(f"\n**{b}**: {len(groups)} classes with unread functions, largest first (functions, bytes)\n")
        for name, sizes in sorted(groups.items(), key=lambda g: (-len(g[1]), -sum(g[1]), g[0]))[:top]:
            print(f"- `{name}` {len(sizes)}, {sum(sizes):,}")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("binary", nargs="*", help="only these binaries")
    p.add_argument("--top", type=int, default=20, help="how many classes to list for each (20)")
    p.add_argument("--unread", metavar="CLASS", help="list one class's unread functions")
    p.add_argument("--add", nargs="+", metavar="ARG", help="PR VERDICT BINARY:ADDRESS[-ADDRESS] ...")
    p.add_argument("--check", action="store_true", help="check the file against the ledger")
    p.add_argument("--merge", nargs="*", metavar="FILE", help="settle read.csv's conflicts, or join two copies")
    a = p.parse_args()
    if a.check:
        sys.exit(check())
    if a.merge is not None:
        if len(a.merge) not in (0, 2):
            p.error("--merge takes no files, or two")
        sys.exit(merge([Path(f) for f in a.merge] or [READ]))
    if a.add:
        if len(a.add) < 3:
            p.error("--add needs a pull request, a verdict and at least one function")
        return add(a.add[0], a.add[1], a.add[2:])
    binaries = [b.replace(".dll", "") for b in a.binary] or PAIRED
    for b in binaries:
        if b not in PAIRED:
            p.error(f"no such binary: {b} (one of {', '.join(PAIRED)})")
    report(binaries, a.top, a.unread)


if __name__ == "__main__":
    main()
