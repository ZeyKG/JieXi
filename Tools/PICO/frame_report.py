"""Summarize complete PICO gameplay phases and non-crossing frame windows.
Pass an unedited development log and a new .csv path. No device access.
"""
import argparse
import csv
import re
from datetime import datetime
from pathlib import Path

STAMP = re.compile(r"^\[([0-9.:-]+)\].*?JX_(V70 start|FRAME|COST|RENDER|PHASE_PERF) (.*)")
FIELDS = re.compile(r"([a-z0-9_]+)=([-0-9.]+)")


def rows(source):
    start = 0
    windows = []
    sample = None
    seen_boss = False
    for line in source:
        match = STAMP.search(line)
        if not match:
            continue
        stamp, event, body = match.groups()
        now = datetime.strptime(stamp, "%Y.%m.%d-%H.%M.%S:%f")
        data = dict(FIELDS.findall(body))
        if event == "V70 start":
            windows.clear()
            start += 1
            sample = None
            seen_boss = False
        elif event == "FRAME":
            sample = (now, data) if data.get("state") == "7" else None
        elif event in ("COST", "RENDER") and sample:
            end, frame = sample
            if abs((now - end).total_seconds()) > 0.5:
                sample = None
                continue
            frame.update(data)
            if event == "RENDER":
                if "samples" in frame and float(frame["fps"]) > 0:
                    windows.append(sample)
                sample = None
        elif event == "PHASE_PERF":
            boss = data["boss"] == "1"
            segment = "BOSS" if boss else ("后段" if seen_boss else "前段")
            seen_boss |= boss
            # A 10 s sample can include loading, a menu or a phase boundary.
            # Keep only wholly included samples, with margin for rounded FPS.
            included = []
            for end, frame in windows:
                age = (now - end).total_seconds()
                if (frame["song"] == data["song"] and frame["hard"] == data["hard"]
                        and 0 <= age and age + int(frame["samples"]) / float(frame["fps"]) + .05 <= float(data["seconds"])):
                    included.append(frame)
            windows.clear()
            sample = None
            count = int(data["frames"])
            if not count:
                continue
            def average(name):
                if not included or not all(name in f for f in included):
                    return ""
                return round(sum(float(f[name]) * int(f["samples"]) for f in included)
                             / sum(int(f["samples"]) for f in included), 2)
            yield [start, ["倒悬之城", "天体回廊", "自由选曲"][int(data["song"])],
                   "困难" if int(data["hard"]) else "普通", segment, stamp,
                   data["seconds"], count, data["fps"], data["p95_ms"], data["peak_ms"],
                   round(100 * int(data["over20"]) / count, 2), round(100 * int(data["over33"]) / count, 2),
                   len(included), average("game_ms"), average("render_ms"), average("rhi_ms")]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with args.log.open(encoding="utf-8-sig", errors="replace") as source:
        phases = list(rows(source))
    if not phases:
        parser.error("No recorded JX_PHASE_PERF phases")
    with args.output.open("x", encoding="utf-8-sig", newline="") as target:
        writer = csv.writer(target)
        writer.writerow(["局序", "关卡", "模式", "阶段", "日志结束时间", "时长秒", "帧数", "平均FPS",
                         "P95毫秒", "峰值毫秒", "超过20毫秒百分比", "超过33.33毫秒百分比", "完整窗口数",
                         "游戏线程毫秒含等待", "渲染线程毫秒", "RHI毫秒"])
        writer.writerows(phases)

