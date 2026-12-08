#!/usr/bin/env python3
"""X-HiBer-CCM 占用报告：从链接 map 解析 CCM 的真实占用。

用法：
    python ccm_report.py <map 文件> [--region CCMRAM]

输出三部分（全部按实际用量计算，不再有"整段 64K"假占用）：
  1. 命名静态块逐块表：块名、字节数、地址（来自 .xh_ccm.obj.* 输入段）
  2. CCM 指令段占用（.xh_ccm_code）
  3. 汇总：静态合计 / 运行期池可用 / CCM 总量的占用率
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
        print(f"ccm_report: 打不开 map 文件: {e}", file=sys.stderr)
        return 1

    origin, length = parse_region(lines, args.region)
    if origin is None:
        print(f"ccm_report: map 里找不到内存区 {args.region}", file=sys.stderr)
        return 1

    blocks = parse_static_blocks(lines)
    s_static = parse_symbol(lines, "_sxh_ccm")
    e_static = parse_symbol(lines, "_exh_ccm")
    s_code = parse_symbol(lines, "_sxh_ccm_code")
    e_code = parse_symbol(lines, "_exh_ccm_code")
    s_pool = parse_symbol(lines, "_sxh_ccm_pool")
    e_pool = parse_symbol(lines, "_exh_ccm_pool")

    print("=" * 64)
    print(f"X-HiBer-CCM 占用报告（{args.region}: 0x{origin:08X}..0x{origin + length:08X}, "
          f"{length // 1024} KB）")
    print("=" * 64)

    if blocks:
        print(f"{'命名静态块':<40} {'字节':>8}  地址")
        for name, addr, size in sorted(blocks, key=lambda b: b[1]):
            short = name.rsplit(".", 1)[-1] if ".xh_ccm.obj." in name else name
            print(f"  {short:<38} {size:>8}  0x{addr:08X}")
    else:
        print("命名静态块：无（.xh_ccm.obj.* 为空）")

    code_used = (e_code - s_code) if (s_code is not None and e_code is not None) else 0
    static_used = (e_static - s_static) if (s_static is not None and e_static is not None) else 0
    pool_size = (e_pool - s_pool) if (s_pool is not None and e_pool is not None) else None

    print("-" * 64)
    print(f"CCM 指令段（.xh_ccm_code）: {code_used} B")
    print(f"命名静态块合计:            {static_used} B")
    if pool_size is not None:
        print(f"运行期池可用（未计入占用）: {pool_size} B")
    else:
        print("运行期池可用: 链接片段未导出池符号（用芯片默认区间）")
    total_used = code_used + static_used
    pct = total_used * 100.0 / length
    print(f"实际占用合计: {total_used} B / {length} B = {pct:.2f}%")
    print("（池内的运行期分配由 XH_CCM_v1_GetStats 在运行时统计）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
