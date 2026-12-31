#!/usr/bin/env python3
"""Build and run the pixel-accurate headless LVGL 9.6 simulator for all 7 Wayfinder screens.

Compiles the exact firmware/src/ui/nav_face.cpp against the real LVGL 9.6 library
and base-firmware esp32/lv_conf.h, renders round RGBA 468x468 PNGs into qa_screenshots/.
"""
from __future__ import annotations

import concurrent.futures
import hashlib
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import lvgl_replay  # noqa: E402

LVGL_ROOT = ROOT / "base-firmware" / "m5stack-stopwatch-casio" / ".pio" / "libdeps" / "m5stack-stopwatch" / "lvgl"
LV_CONF_DIR = ROOT / "base-firmware" / "m5stack-stopwatch-casio" / "include" / "esp32"
BUILD_DIR = ROOT / "out" / "lvgl_sim"
OBJ_DIR = BUILD_DIR / "obj"
OUT_DIR = ROOT / "qa_screenshots"

GCC = "C:/msys64/ucrt64/bin/gcc.exe"
GXX = "C:/msys64/ucrt64/bin/g++.exe"

COMMON_INCLUDES = [
    f"-I{ROOT / 'tools' / 'sim_shims'}",
    f"-I{LV_CONF_DIR}",
    f"-I{LVGL_ROOT}",
    f"-I{LVGL_ROOT / 'src'}",
    f"-I{ROOT / 'include'}",
    f"-I{ROOT / 'core'}",
    f"-I{ROOT / 'firmware' / 'src'}",
]

SKIP_SUBDIRS = ("drivers", "examples", "tests", "demos", "libs", "others")


def collect_lvgl_sources() -> list[Path]:
    out: list[Path] = []
    src_root = LVGL_ROOT / "src"
    for p in sorted(src_root.rglob("*.c")):
        rel = p.relative_to(src_root).parts
        if rel[0] in SKIP_SUBDIRS:
            continue
        out.append(p)
    return out


def obj_path_for(src: Path) -> Path:
    digest = hashlib.sha1(str(src).encode("utf-8")).hexdigest()[:10]
    return OBJ_DIR / f"{src.stem}_{digest}.o"


def compile_one(args: tuple[Path, str, list[str]]) -> tuple[bool, Path, str]:
    src, compiler, flags = args
    obj = obj_path_for(src)
    # Rebuild if missing or older than source.
    if obj.exists() and obj.stat().st_mtime >= src.stat().st_mtime:
        return True, obj, ""
    cmd = [compiler, *flags, *COMMON_INCLUDES, "-c", str(src), "-o", str(obj)]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        return False, obj, f"{src.name}:\n{res.stderr[:1200]}"
    return True, obj, ""


def main() -> int:
    if not LVGL_ROOT.exists():
        print(f"ERROR: LVGL 9.6 not found at {LVGL_ROOT}", file=sys.stderr)
        return 1

    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    c_flags = ["-O1", "-std=c11", "-D", "LV_CONF_INCLUDE_SIMPLE", "-w"]
    cpp_flags = ["-O1", "-std=c++17", "-D", "LV_CONF_INCLUDE_SIMPLE", "-D", "WAYFINDER_SIM=1", "-Wall"]

    lvgl_srcs = collect_lvgl_sources()
    cpp_srcs = [
        ROOT / "tools" / "lvgl_sim.cpp",
        ROOT / "firmware" / "src" / "ui" / "nav_face.cpp",
        ROOT / "core" / "geo.cpp",
        ROOT / "core" / "nav_model.cpp",
        ROOT / "core" / "raster.cpp",
        ROOT / "core" / "tpath.cpp",
        ROOT / "core" / "tpath_messages.cpp",
        ROOT / "core" / "tpath_protocol.cpp",
    ]
    # Remove any nonexistent optional core file cleanly
    cpp_srcs = [p for p in cpp_srcs if p.exists()]

    jobs: list[tuple[Path, str, list[str]]] = []
    for s in lvgl_srcs:
        jobs.append((s, GCC, c_flags))
    for s in cpp_srcs:
        # Always recompile app/sim cpp files (fast)
        obj = obj_path_for(s)
        if obj.exists():
            obj.unlink()
        jobs.append((s, GXX, cpp_flags))

    print(f"Compiling {len(lvgl_srcs)} LVGL 9.6 files + {len(cpp_srcs)} Wayfinder files...")
    objs: list[Path] = []
    errors: list[str] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(4, os.cpu_count() or 4)) as ex:
        for ok, obj, err in ex.map(compile_one, jobs):
            if ok:
                objs.append(obj)
            else:
                errors.append(err)

    if errors:
        print("COMPILE ERRORS:\n" + "\n---\n".join(errors[:5]), file=sys.stderr)
        return 1

    exe = BUILD_DIR / "lvgl_sim.exe"
    rsp = BUILD_DIR / "objs.rsp"
    rsp.write_text("\n".join(f'"{o.as_posix()}"' for o in objs), encoding="utf-8")
    link = subprocess.run([GXX, f"@{rsp}", "-o", str(exe), "-lm"], capture_output=True, text=True)
    if link.returncode != 0:
        print("LINK ERROR:\n" + link.stderr[:2500], file=sys.stderr)
        return 1

    raw_dir = BUILD_DIR / "raw"
    raw_dir.mkdir(parents=True, exist_ok=True)
    run = subprocess.run([str(exe), str(raw_dir)], capture_output=True, text=True)
    print(run.stdout)
    if run.returncode != 0:
        print(run.stderr, file=sys.stderr)
        return 1

    names = [
        "sim_01_map",
        "sim_02_map_zoomed",
        "sim_03_map_hazard",
        "sim_04_glance",
        "sim_05_compass",
        "sim_06_ride",
        "sim_07_standby",
    ]
    for name in names:
        raw_path = raw_dir / f"{name}.rgb565"
        png_path = OUT_DIR / f"{name}.png"
        lvgl_replay.write_png(png_path, raw_path.read_bytes(), circular=True, size=468)
        print(f"Saved {png_path.relative_to(ROOT)} ({png_path.stat().st_size:,} B)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
