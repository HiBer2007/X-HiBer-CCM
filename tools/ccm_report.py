#!/usr/bin/env python3
"""X-HiBer-CCM occupancy report: parse the link map for real CCM usage.

Usage:
    python ccm_report.py <map file> [--region CCMRAM]

Output (all build-log safe ASCII, tabs for column alignment):
  1. Named static blocks: name, bytes, address (from .xh_ccm.obj.* input sections)
  2. CCM code section usage (.xh_ccm_code)
  3. Summary: static total / runtime pool available / occupancy percentage
"""

import argparse
import re
import sys


def parse_region(lines, region_name):
    """从 'Memory Configuration' 表取区域 origin/length。"""
    in_cfg = False
    origin = length = None
    for line in lines:
        if re.match(r"\s*Memory Configuration\s*$", line):
            in_cfg = True
            continue
        if in_cfg:
            m = re.match(rf"\s*Name\s+Origin\s+Length", line, re.I)
            if m:
                continue
            m = re.match(rf"^\s*{region_name}\s+(\S+)\s+(\S+)", line)
            if m:
                origin = int(m.group(1), 0)
                length = int(m.group(2), 0)
                break
    return origin, length


def parse_static_blocks(lines):
    """收集 .xh_ccm.obj.* 输入段。

    GNU ld 的 map 格式：段名单独一行（可能很长被折行），下一行是
    '0x地址  0x大小  目标文件'。按两行配对解析。
    """
    blocks = []
    i = 0
    n = len(lines)
    while i < n:
        m = re.match(r"^\s*(\S*\.xh_ccm\.obj\.\S+)$", lines[i])
        if m:
            # 段名可能被折行（很长的路径），向后找地址行
            j = i + 1
            while j < n:
                mm = re.match(r"^\s*(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s", lines[j])
                if mm:
                    blocks.append((m.group(1), int(mm.group(1), 0), int(mm.group(2), 0)))
                    i = j
                    break
                if re.match(r"^\s*\S", lines[j]) and not lines[j].startswith(" " * 16):
                    break  # 不是地址行，放弃这一段
                j += 1
        i += 1
    return blocks


def parse_symbol(lines, symbol):
    """取链接符号地址。行格式：'  0x10000000   _sxh_ccm = .'"""
    pat = re.compile(rf"^\s*(0x[0-9a-fA-F]+)\s+{symbol}\b")
    for line in lines:
        m = pat.match(line)
        if m:
            return int(m.group(1), 0)
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("map_file")
    ap.add_argument("--region", default="CCMRAM")
    args = ap.parse_args()

    try:
        with open(args.map_file, "r", encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
    except OSError as e:
        print(f"ccm_report: cannot open map file: {e}", file=sys.stderr)
        return 1

    origin, length = parse_region(lines, args.region)
    if origin is None:
        print(f"ccm_report: memory region {args.region} not found in map", file=sys.stderr)
        return 1

    blocks = parse_static_blocks(lines)
    s_static = parse_symbol(lines, "_sxh_ccm")
    e_static = parse_symbol(lines, "_exh_ccm")
    s_code = parse_symbol(lines, "_sxh_ccm_code")
    e_code = parse_symbol(lines, "_exh_ccm_code")
    s_pool = parse_symbol(lines, "_sxh_ccm_pool")
    e_pool = parse_symbol(lines, "_exh_ccm_pool")

    print("=" * 64)
    print(f"X-HiBer-CCM occupancy report "
          f"({args.region}: 0x{origin:08X}..0x{origin + length:08X}, {length // 1024} KB)")
    print("=" * 64)

    if blocks:
        rows = []
        for name, addr, size in sorted(blocks, key=lambda b: b[1]):
            short = name.rsplit(".", 1)[-1] if ".xh_ccm.obj." in name else name
            rows.append((short, str(size), f"0x{addr:08X}"))

        # Pad EVERY column to a tab stop (multiple of 8) using the widest
        # value actually present, then emit one real tab. Column N+1 always
        # starts at a tab stop no matter how large a value grows (millions,
        # billions, longer symbol names), and alignment is still the
        # terminal's job -- no hand-guessed space counts.
        def tab_width(values):
            w = max(len(v) for v in values)
            return ((w + 7) // 8) * 8

        heads = ("Named static block", "bytes", "address")
        cols = [list(c) for c in zip(heads, *rows)] if rows else [[h] for h in heads]
        w0 = tab_width(cols[0])
        w1 = tab_width(cols[1])
        print(f"{heads[0]:<{w0}}\t{heads[1]:>{w1}}\t{heads[2]}")
        for short, size, addr in rows:
            print(f"{short:<{w0}}\t{size:>{w1}}\t{addr}")
    else:
        print("Named static blocks: none (.xh_ccm.obj.* is empty)")

    code_used = (e_code - s_code) if (s_code is not None and e_code is not None) else 0
    static_used = (e_static - s_static) if (s_static is not None and e_static is not None) else 0
    pool_size = (e_pool - s_pool) if (s_pool is not None and e_pool is not None) else None
    region_overflow = False
    if pool_size is not None and pool_size < 0:
        # Sections grew past the region end: never print a negative "available".
        pool_size = 0
        region_overflow = True

    print("-" * 64)
    summary = [
        ("CCM code section (.xh_ccm_code)", f"{code_used} B"),
        ("Named static blocks total", f"{static_used} B"),
    ]
    if pool_size is not None:
        if region_overflow:
            summary.append(("Runtime pool available (not counted as used)",
                            "0 B  <-- REGION OVERFLOW: sections exceed CCM end"))
        else:
            summary.append(("Runtime pool available (not counted as used)", f"{pool_size} B"))
    else:
        summary.append(("Runtime pool available", "pool symbols not exported (chip default)"))
    sw = ((max(len(label) for label, _ in summary) + 7) // 8) * 8
    for label, value in summary:
        print(f"{label:<{sw}}\t{value}")
    total_used = code_used + static_used
    pct = total_used * 100.0 / length
    print(f"Total actual usage: {total_used} B / {length} B = {pct:.2f}%")
    if region_overflow:
        print("ERROR: CCM sections overflow the region; fix sizes or the linker fragment.")
    print("(runtime allocations inside the pool are tracked by XH_CCM_v1_GetStats)")
    return 1 if region_overflow else 0


if __name__ == "__main__":
    sys.exit(main())
