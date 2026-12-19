#!/usr/bin/env python3
"""Compare the binary layout of every kernel struct/union and every enum
between kernel trees, from the DWARF of tools/abiprobe/abi_probe.o built
against each (see README.md). Needs pyelftools.

  abi_diff.py dump abi_probe.o > layout.json
  abi_diff.py diff A.json B.json [--watch struct,struct,...]

The diff lists every named struct/union whose size or any member offset
differs, and every enumerator whose value differs (inline code in a module
bakes enum values, e.g. vm_event_item indexes, into its instructions).
"""
import json, sys
from elftools.elf.elffile import ELFFile


def strip_type(die):
    while die is not None and die.tag in ("DW_TAG_typedef", "DW_TAG_const_type",
                                          "DW_TAG_volatile_type"):
        if "DW_AT_type" not in die.attributes:
            return None
        die = die.get_DIE_from_attribute("DW_AT_type")
    return die


def member_offset(m):
    a = m.attributes.get("DW_AT_data_member_location")
    off = a.value if a is not None and isinstance(a.value, int) else 0
    bo = m.attributes.get("DW_AT_data_bit_offset")
    if bo is not None:
        return off * 8 + bo.value
    bo = m.attributes.get("DW_AT_bit_offset")
    return off * 8 + (bo.value if bo is not None else 0)


def flatten(die, prefix, out, depth=0):
    """members of die (struct/union), anonymous members expanded, as name->bit offset"""
    for m in die.iter_children():
        if m.tag != "DW_TAG_member":
            continue
        name = m.attributes.get("DW_AT_name")
        name = name.value.decode() if name else None
        off = member_offset(m)
        t = strip_type(m.get_DIE_from_attribute("DW_AT_type")) if "DW_AT_type" in m.attributes else None
        size = t.attributes["DW_AT_byte_size"].value if t is not None and "DW_AT_byte_size" in t.attributes else None
        if name is None and t is not None and t.tag in ("DW_TAG_structure_type", "DW_TAG_union_type") and depth < 8:
            sub = {}
            flatten(t, "", sub, depth + 1)
            for k, (o, s) in sub.items():
                out[prefix + k] = (off + o, s)
        else:
            out[prefix + (name or "?")] = (off, size)


def dump(path):
    structs, enums = {}, {}
    with open(path, "rb") as f:
        elf = ELFFile(f)
        dw = elf.get_dwarf_info()
        for cu in dw.iter_CUs():
            for die in cu.iter_DIEs():
                if die.tag in ("DW_TAG_structure_type", "DW_TAG_union_type"):
                    if "DW_AT_name" not in die.attributes or "DW_AT_declaration" in die.attributes:
                        continue
                    name = ("union " if die.tag == "DW_TAG_union_type" else "struct ") + die.attributes["DW_AT_name"].value.decode()
                    if name in structs:
                        continue
                    mem = {}
                    flatten(die, "", mem)
                    structs[name] = {"size": die.attributes.get("DW_AT_byte_size").value if "DW_AT_byte_size" in die.attributes else None,
                                     "members": mem}
                elif die.tag == "DW_TAG_enumerator":
                    n = die.attributes["DW_AT_name"].value.decode()
                    enums.setdefault(n, die.attributes["DW_AT_const_value"].value)
    json.dump({"structs": structs, "enums": enums}, sys.stdout, sort_keys=True)


def diff(a, b, watch):
    A, B = json.load(open(a)), json.load(open(b))
    n = 0
    for name in sorted(set(A["structs"]) | set(B["structs"])):
        sa, sb = A["structs"].get(name), B["structs"].get(name)
        if sa is None or sb is None:
            print(f"ONLY_IN_{'B' if sa is None else 'A'} {name}")
            n += 1
            continue
        if sa["size"] != sb["size"] or sa["members"] != sb["members"]:
            ch = [k for k in sorted(set(sa["members"]) | set(sb["members"]))
                  if sa["members"].get(k) != sb["members"].get(k)]
            print(f"LAYOUT {name}: size {sa['size']} -> {sb['size']}; members changed: "
                  + ", ".join(f"{k}@{sa['members'].get(k, ['-'])[0]}->{sb['members'].get(k, ['-'])[0]}" for k in ch[:12])
                  + (" ..." if len(ch) > 12 else ""))
            n += 1
    for e in sorted(set(A["enums"]) | set(B["enums"])):
        if A["enums"].get(e) != B["enums"].get(e):
            print(f"ENUM {e}: {A['enums'].get(e)} -> {B['enums'].get(e)}")
            n += 1
    for w in watch:
        for t in ("struct " + w, "union " + w):
            if t in A["structs"]:
                print(f"WATCH {t}: size {A['structs'][t]['size']} / {B['structs'].get(t, {}).get('size')}")
    print(f"structs A {len(A['structs'])} B {len(B['structs'])}, enumerators {len(A['enums'])}/{len(B['enums'])}; differences: {n}")


if __name__ == "__main__":
    if sys.argv[1] == "dump":
        dump(sys.argv[2])
    else:
        watch = []
        if "--watch" in sys.argv:
            watch = sys.argv[sys.argv.index("--watch") + 1].split(",")
        diff(sys.argv[2], sys.argv[3], watch)
