#!/usr/bin/env python3
"""List every tr() key used by the Online Music interface of the shell (src/ytmusic*.inc.c) for
tests/ytmusic_i18n_test.c. Usage: python3 tests/ytmusic_keys.py > /tmp/ym_keys.txt"""
import glob
import os
import re

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
keys = {"Música online"}   # the title of the interface (the launcher label comes from the package)
for f in glob.glob(os.path.join(root, "src", "ytmusic*.inc.c")):
    text = open(f, encoding="utf-8").read()
    keys.update(re.findall(r'tr\("([^"]*)"\)', text))
text = open(os.path.join(root, "src", "ytmusic_ui.inc.c"), encoding="utf-8").read()
m = re.search(r"TK\[4\] = \{([^}]*)\}", text)
if m:
    keys.update(re.findall(r'"([^"]*)"', m.group(1)))
keys.discard("")
for k in sorted(keys):
    print(k)
