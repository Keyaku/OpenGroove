"""A reader for the engine's .bdat files (.claude/docs/engine/CONTENT.md "The `.bdat` grammar"), for the tools.

read(path) -> {section: {"keys": {key: [values]}, "columns": [names], "rows": [[values]]}}; a value is an int when it
reads as one (decimal, 0x hex, negative), else its text (a quoted string without its quotes). Repeated sections keep
their first; the tools read the generated files, which have none.
"""
import re

_TOKEN = re.compile(r'"([^"]*)"|([^\s#"]+)')


def _value(quoted, word):
    if quoted is not None:
        return quoted
    try:
        return int(word, 0)
    except ValueError:
        return word


def _values(text):
    out = []
    for m in _TOKEN.finditer(text):
        if m.group(2) is not None and m.group(2).startswith("#"):
            break
        out.append(_value(m.group(1), m.group(2)))
    return out


def _strip_comment(line):
    """The line without its comment (a # outside a quoted string)."""
    inside = False
    for i, c in enumerate(line):
        if c == '"':
            inside = not inside
        elif c == "#" and not inside:
            return line[:i]
    return line


def read(path):
    sections, cur = {}, None
    for line in open(path, encoding="utf-8"):
        line = _strip_comment(line).strip()
        if not line:
            continue
        if line.startswith("["):
            head = line[1:line.index("]")]
            name, _, cols = head.partition(":")
            name = name.strip()
            cur = sections.setdefault(name, {"keys": {}, "columns": cols.split(), "rows": []})
            continue
        if cur is None:
            continue
        if not cur["columns"] and "=" in line:
            key, _, rest = line.partition("=")
            cur["keys"][key.strip()] = _values(rest)
        else:
            cur["rows"].append(_values(line))
    return sections
