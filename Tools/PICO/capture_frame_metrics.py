r"""Read-only PICO 4 Ultra development profiling for JieXi. Start before a round.
. .\Tools\PICO\Use-AndroidToolchain.ps1
python Tools/PICO/capture_frame_metrics.py --serial SERIAL --seconds 360
Stop with Ctrl+C to finish early. No app commands, video, global log clears or settings changes.
"""
import argparse
import csv
from datetime import datetime, timedelta, timezone
import math
from pathlib import Path
import re
import statistics
import subprocess
import time

import frame_report

PKG = "com.betweenworlds.jiexi"
UE_LOG = f"/sdcard/Android/data/{PKG}/files/UnrealGame/VRPico/VRPico/Saved/Logs/VRPico.log"
STAMP = "%Y.%m.%d-%H.%M.%S:%f"
METRIC = re.compile(r"^\s*(\d+\.\d+).*?\bPxrMetric\b.*?FPS=(\d+)/(\d+),.*?FrmGpu=([\d.]+)ms,.*?"
                    r"GPU=(\d+)%/(\d+)Mhz,GPUTemp=([\d.]+)C,.*?Pkg=" + re.escape(PKG) + r",")
TARGET = ("UTC", "FPS", "RefreshHz", "FrmGpuMs", "GpuPercent", "GpuMHz", "GpuTempC")
CPU = re.compile(r"^\s*(\d+\.\d+).*?\bJXActive\b.*?song=(\d+) state=(\d+) phase=(\d+) fps=([\d.]+) "
                 r"gt_busy_ms=([\d.]+) cpu_cores=([\d.]+)")


def parse_cpu(line):
    m = CPU.match(line)
    if not m:
        return None
    return (datetime.fromtimestamp(float(m[1]), timezone.utc).replace(tzinfo=None),
            int(m[2]), int(m[3]), int(m[4]), float(m[5]), float(m[6]), float(m[7]))


def parse_metric(line):
    m = METRIC.match(line)
    if not m:
        return None
    stamp = datetime.fromtimestamp(float(m[1]), timezone.utc).replace(tzinfo=None)
    return (stamp, int(m[2]), int(m[3]), float(m[4]), int(m[5]), int(m[6]), float(m[7]))


def summarize(source, samples, path, cpu=()):
    # Timestamp UE phase END, not the next menu frame. Do not assign nearby
    # idle-room observations to gameplay just because combat data are absent.
    phases = list(frame_report.rows(source))
    with path.open("x", encoding="utf-8-sig", newline="") as report:
        out = csv.writer(report)
        out.writerow(["局序", "关卡", "难度", "阶段", "结束时间UTC", "时长秒", "实际平均FPS", "P95毫秒",
                      "重叠采样秒数约", "有效性", "设备FrmGpu中位毫秒", "设备FrmGpu P95毫秒",
                      "GPU占用中位百分比", "GPU频率中位MHz", "GPU最高温度C",
                      "CPU采样数", "游戏线程实际CPU中位毫秒每帧", "应用CPU平均占用核数"])
        for row in phases:
            end = datetime.strptime(row[4], STAMP)
            duration = float(row[5])
            start = end - timedelta(seconds=duration)
            # Allow one second for the runtime's first sampling interval.
            subset = [s for s in samples if start + timedelta(seconds=1) <= s[0] <= end]
            reliable = len(subset) >= max(5, duration * .8)
            values = [""] * 5
            if reliable:
                times = sorted(s[3] for s in subset)
                values = [statistics.median(times), times[math.ceil(.95 * len(times)) - 1],
                          statistics.median(s[4] for s in subset), statistics.median(s[5] for s in subset),
                          max(s[6] for s in subset)]
            active = [s for s in cpu if start <= s[0] <= end and s[3] == (2 if row[3] == "BOSS" else 1)]
            cpu_values = ["", ""]
            if len(active) >= max(5, duration * .8):
                cpu_values = [round(statistics.median(s[5] for s in active), 3),
                              round(statistics.mean(s[6] for s in active), 3)]
            out.writerow([*row[:6], row[7], row[8], len(subset), "已对齐" if reliable else "同期样本不足",
                          *values, len(active), *cpu_values])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--serial", required=True)
    parser.add_argument("--seconds", type=int, default=360)
    parser.add_argument("--since-epoch",type=int,help="Include available earlier app samples from this launch.")
    args = parser.parse_args()
    if not 1 <= args.seconds <= 3600:
        parser.error("Use a capture duration of 1 to 3600 seconds.")
    def adb(*parts):
        return subprocess.run(["adb", "-s", args.serial, *parts], check=True, timeout=15,
                              stdout=subprocess.PIPE, encoding="utf-8", errors="replace").stdout
    model = adb("shell", "getprop", "ro.product.model").strip()
    if model != "A9210":
        parser.error("This capture targets the PICO 4 Ultra A9210.")
    output = Path(__file__).resolve().parents[2] / "Saved/Port/Reports" / datetime.now().strftime("Ultra_%Y%m%d_%H%M%S")
    output.mkdir(parents=True, exist_ok=False)
    print(output, flush=True)
    samples = {}
    cpu = {}
    # Use epoch on the headset so changes to PC or Android timezone don't shift the comparison.
    started = int(adb("shell", "date", "+%s").strip())
    if args.since_epoch is not None:
        started = min(started, max(started-3600, args.since_epoch))
    deadline = time.monotonic() + args.seconds
    def snapshot():
        # A user may unplug USB or relaunch immediately after results. Keep
        # each completed phase even if the app subsequently rotates its log.
        incoming = output / "incoming.log"
        try:
            adb("pull", "-q", UE_LOG, str(incoming))
            report = output / "runtime.log"
            incoming.replace(report)
            with report.open(encoding="utf-8-sig", errors="replace") as src:
                phases = [line for line in src if "JX_PHASE_PERF " in line or "JX_V70 start " in line
                          or "JX_FRAME " in line or "JX_COST " in line or "JX_RENDER " in line
                          or "JX_PHASE_CACHE " in line or "JX_PHASE_BUDGET " in line
                          or "JX_LONG_FRAME " in line or "JX_EYE_BUFFER " in line or "JX_RIFT music " in line]
            history = output / "phase_history.log"
            merged = set(history.read_text(encoding="utf-8").splitlines() if history.exists() else ())
            merged.update(line.rstrip() for line in phases if line.startswith("[") and
                          line[1:24] >= earliest.strftime(STAMP)[:23])
            rows = sorted(merged)
            history.write_text("\n".join(rows)+"\n", encoding="utf-8")
            result = output / "aligned.next.csv"
            if not result.exists():
                summarize(rows, samples.values(), result, cpu.values())
            result.replace(output / "aligned.csv")
        except (OSError, subprocess.CalledProcessError, subprocess.TimeoutExpired) as error:
            print("Snapshot unavailable. Keeping the last saved files.",error, flush=True)
    phase = None
    changed = False
    with (output / "runtime_metrics.csv").open("x", newline="", encoding="utf-8-sig") as f, \
            (output / "cpu.csv").open("x", newline="", encoding="utf-8-sig") as g:
        writer = csv.writer(f)
        writer.writerow(TARGET)
        cpu_writer = csv.writer(g)
        cpu_writer.writerow(("UTC","Song","State","Phase","FPS","ActiveGameMsPerFrame","ProcessCores"))
        earliest = datetime.fromtimestamp(started, timezone.utc).replace(tzinfo=None)
        try:
            while True:
                remaining = deadline - time.monotonic()
                if remaining > 0:
                    time.sleep(min(4, remaining))
                try:
                    raw = adb("logcat", "-d", "-v", "epoch", "-T", "14000", "PxrMetric:I", "JXActive:I", "*:S")
                except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
                    if time.monotonic() >= deadline or (output / "finish").exists():
                        break
                    continue
                previous = len(samples), len(cpu)
                for line in raw.splitlines():
                    active = parse_cpu(line)
                    if active and active[0] >= earliest and active[0] not in cpu:
                        if phase and phase != active[3]:
                            changed = True
                        phase = active[3]
                        cpu[active[0]] = active
                        cpu_writer.writerow(active)
                        continue
                    data = parse_metric(line)
                    if not data or data[0] in samples or data[0] < earliest:
                        continue
                    samples[data[0]] = data
                    writer.writerow(data)
                f.flush()
                g.flush()
                if (len(samples),len(cpu)) != previous:
                    latest_gpu = samples[max(samples)] if len(samples) > previous[0] else None
                    latest_cpu = cpu[max(cpu)] if len(cpu) > previous[1] else None
                    print("CPU", latest_cpu, "PICO", latest_gpu, flush=True)
                if changed:
                    snapshot()
                    changed = False
                if time.monotonic() >= deadline or (output / "finish").exists():
                    break
        except KeyboardInterrupt:
            pass
    snapshot()
    print(len(samples), "PICO and", len(cpu), "CPU samples. See aligned.csv for coverage by phase.")


if __name__ == "__main__":
    main()

