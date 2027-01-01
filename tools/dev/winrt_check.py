#!/usr/bin/env python3
"""The Windows Runtime interfaces of engine/src/net/winrt_bt.h against Microsoft's own metadata, as its windows-rs project
(github.com/microsoft/windows-rs, MIT) publishes it in Rust: each interface's id, its methods' names and order, and the event
handlers' ids (version 5 UUIDs of their signatures).

    tools/dev/winrt_check.py [DIR]

DIR holds the files read (made and filled from GitHub when missing; default a directory of the system's for temporary
files). Exit status 1 on a difference."""
import hashlib
import os
import re
import sys
import tempfile
import urllib.request
import uuid

BASE = "https://raw.githubusercontent.com/microsoft/windows-rs/master/crates/libs/windows/src/Windows/"
MODULES = ["Devices/Bluetooth", "Devices/Bluetooth/Advertisement", "Devices/Bluetooth/GenericAttributeProfile",
           "Storage/Streams", "Foundation"]
HEADER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "engine", "src", "net", "winrt_bt.h")
HANDLER = "9de1c534-6ae1-11e0-84e1-18a905bcc53f"      # TypedEventHandler<Sender, Args>
NAMESPACE = uuid.UUID("11f47ad5-7b73-42c0-abae-878b1e16adee")


def read(folder):
    """{interface: (id, [methods])} and {class: its namespace}, of every module."""
    os.makedirs(folder, exist_ok=True)
    interfaces, classes = {}, {}
    for module in MODULES:
        path = os.path.join(folder, module.replace("/", "_") + ".rs")
        if not os.path.exists(path):
            with urllib.request.urlopen(BASE + module + "/mod.rs", timeout=30) as r:
                text = r.read()
            with open(path, "wb") as f:
                f.write(text)
        with open(path, encoding="utf-8") as f:
            text = f.read()
        flat = " ".join(text.split())
        for m in re.finditer(r"define_(?:winrt_)?interface!\( ?(\w+), \w+, (0x[0-9a-f_]+)", flat):
            interfaces[m.group(1)] = [uuid.UUID(int=int(m.group(2).replace("_", ""), 16)), []]
        for m in re.finditer(r"pub struct (\w+)_Vtbl \{(.*?)\n\}", text, re.S):
            if m.group(1) not in interfaces:
                continue
            for name in re.findall(r"\bpub (\w+):", m.group(2)):
                if name != "base__" and name not in interfaces[m.group(1)][1]:
                    interfaces[m.group(1)][1].append(name)
        for m in re.finditer(r"for_class::<Self, (\w+)>", flat):
            classes[m.group(1)[1:]] = "Windows." + module.replace("/", ".")
    return interfaces, classes


def guid(numbers):
    n = [int(x, 16) for x in re.findall(r"0x[0-9a-f]+|\b0\b", numbers)]
    return uuid.UUID(fields=(n[0], n[1], n[2], n[3], n[4], int.from_bytes(bytes(n[5:11]), "big")))


def handler_id(interfaces, classes, sender, args):
    parts = ["rc(%s.%s;{%s})" % (classes[c], c, interfaces["I" + c][0]) for c in (sender, args)]
    digest = bytearray(hashlib.sha1(NAMESPACE.bytes + ("pinterface({%s};%s)" % (HANDLER, ";".join(parts))).encode()).digest()[:16])
    digest[6] = digest[6] & 0x0F | 0x50
    digest[8] = digest[8] & 0x3F | 0x80
    return uuid.UUID(bytes=bytes(digest))


def main():
    interfaces, classes = read(sys.argv[1] if len(sys.argv) > 1 else os.path.join(tempfile.gettempdir(), "opengroove-winrt"))
    with open(HEADER, encoding="utf-8") as f:
        header = f.read()
    wrong = checked = 0
    for m in re.finditer(r"^WINRT_INTERFACE\((\w+), (.*?)\)\n(.*?)^WINRT_END", header, re.S | re.M):
        name, numbers, body = m.groups()
        if name.endswith("_"):      # the foundation's: no class of windows-rs' files declares them
            continue
        methods = re.findall(r"WINRT_(?:METHOD0?|SLOT)\((\w+)", body)
        checked += 1
        if name not in interfaces:
            print("%s: not in the metadata" % name)
            wrong += 1
            continue
        known, names = interfaces[name]
        if guid(numbers) != known:
            print("%s: the id is %s, not %s" % (name, known, guid(numbers)))
            wrong += 1
        if methods != names[:len(methods)]:
            print("%s: the methods are %s, not %s" % (name, names[:len(methods)], methods))
            wrong += 1
    for m in re.finditer(r"^WINRT_HANDLER\((\w+), (\w+), (\w+),\s*(.*?)\)$", header, re.S | re.M):
        name, sender, args, numbers = m.groups()
        known = handler_id(interfaces, classes, sender, args)
        checked += 1
        if guid(numbers) != known:
            print("%s: the id is %s, not %s" % (name, known, guid(numbers)))
            wrong += 1
    print("%d interfaces and handlers checked, %d wrong" % (checked, wrong))
    return 1 if wrong or not checked else 0


if __name__ == "__main__":
    sys.exit(main())
