#!/usr/bin/env python3
"""Checks that .claude/docs/engine/CONTENT.md names every function of the scripts' API and no function the API lacks.

The API is declared once in engine/src/script/api_list.h (`BUST_API(owner, table, name, fn, ...)`, the function being
bust.<table>.<name>). CONTENT.md has one bullet a table, starting "- `bust.<table>`:", that names each of its functions
in backticks (`name` or `name(...)`); a table without its bullet, a function its bullet lacks and a backticked name that
looks like a call (`name(`) the table lacks are reported.

  python tools/dev/check_api_doc.py [ROOT]

Exit status 1 when the two differ.
"""
import os
import re
import sys

DOC = "CONTENT" + ".md"


def api(root):
    text = open(os.path.join(root, "engine", "src", "script", "api_list.h"), encoding="utf-8").read()
    out = {}
    for table, name in re.findall(r"BUST_API\((?:FX|STG|OBJ|DRAW|UI|SET), (\w+), (\w+), \w+,", text):
        out.setdefault(table, set()).add(name)
    return out


def documented(root):
    text = open(os.path.join(root, ".claude", "docs", "engine", DOC), encoding="utf-8").read()
    out = {}
    for m in re.finditer(r"^- `bust\.(\w+)`:(.*)$", text, re.M):
        body = m.group(2)
        out[m.group(1)] = (set(re.findall(r"`([a-z_][a-z0-9_]*)(?:[({][^`]*)?`", body)),
                           set(re.findall(r"`([a-z_][a-z0-9_]*)\(", body)))
    return out


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
    declared, docs = api(root), documented(root)
    bad = 0
    for table in sorted(declared):
        if table not in docs:
            print("CONTENT.md has no bullet for bust.%s" % table)
            bad += 1
            continue
        names, calls = docs[table]
        for name in sorted(declared[table] - names):
            print("CONTENT.md does not name bust.%s.%s" % (table, name))
            bad += 1
        for name in sorted(calls - declared[table]):
            print("CONTENT.md names bust.%s.%s, which the API lacks" % (table, name))
            bad += 1
    print("%d functions checked" % sum(len(v) for v in declared.values()) + ("" if not bad else ", %d differences" % bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
