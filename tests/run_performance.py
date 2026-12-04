#!/usr/bin/env python3
"""Compare isolated real-loop runs. Never loads or writes the user's profile.

Example (same command for baseline/optimized, run sequentially on the same GPU):
  python3 tests/run_performance.py --binary /path/Guipper --output /tmp/perf-before
Default: 30s warmup + three 5min runs per scene. --seconds/--repeat can shorten a
smoke check; such a check is explicitly labelled and is not the full benchmark.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SCENES = ["synthetic50", "synthetic100", "savefiles/disregula/disregula-gip.xml", "savefiles/disregula/disregula-gi2p.xml"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=ROOT / "bin/Guipper")
    parser.add_argument("--data", type=Path, default=ROOT / "bin/data")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--scene", action="append", choices=SCENES)
    parser.add_argument("--seconds", type=float, default=300)
    parser.add_argument("--warmup", type=float, default=30)
    parser.add_argument("--repeat", type=int, default=3)
    parser.add_argument("--actions", choices=["panels", "idle"], default="panels")
    args = parser.parse_args()
    if args.seconds <= 0 or args.warmup < 0 or args.repeat < 1:
        parser.error("Positive duration/repeats and nonnegative warmup required")
    binary, data, output = args.binary.resolve(), args.data.resolve(), args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    manifest = {"binary": str(binary), "sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
                "seconds": args.seconds, "warmup": args.warmup, "repeat": args.repeat,
                "actions": args.actions, "scenes": args.scene or SCENES,
                "full_protocol": (args.seconds >= 300 and args.warmup >= 30 and args.repeat >= 3
                                  and set(args.scene or SCENES) == set(SCENES) and args.actions == "panels"),
                "gpu_env": {k: os.environ.get(k) for k in ["__NV_PRIME_RENDER_OFFLOAD", "__GLX_VENDOR_LIBRARY_NAME", "DISPLAY"]}}
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2))
    for scene in args.scene or SCENES:
        for repeat in range(args.repeat):
            name = f"{Path(scene).stem}-{repeat + 1}"
            report = output / f"{name}.json"
            with tempfile.TemporaryDirectory(prefix="guipper-performance-") as tmp:
                work = Path(tmp)
                executable = work / "Guipper"
                shutil.copy2(binary, executable)
                shutil.copytree(data, work / "data")
                if (binary.parent / "libs").is_dir():
                    shutil.copytree(binary.parent / "libs", work / "libs")
                profile = work / "profile"
                config = profile / "config"
                config.mkdir(parents=True)
                # Existing test assets and all future writes remain under work.
                (config / "settings.xml").write_text("<renderwidth>1920</renderwidth><renderheight>1080</renderheight><ndion>0</ndion><spouton>0</spouton><window_open>0</window_open><defaultcompo>savefiles/performance-empty.xml</defaultcompo><audio_enabled>false</audio_enabled>")
                (work / "data/savefiles/performance-empty.xml").write_text("<composition/>")
                env = {k: v for k, v in os.environ.items() if not k.startswith("GUIPPER_") and k not in ("APPIMAGE", "APPDIR")}
                env.update(GUIPPER_USER_ROOT=str(profile), GUIPPER_PROFILE_REPORT=str(report),
                           GUIPPER_PERF_SCENE=scene, GUIPPER_PERF_SECONDS=str(args.seconds),
                           GUIPPER_PERF_WARMUP=str(args.warmup), GUIPPER_PERF_ACTIONS=args.actions)
                print(f"Running {name}: {args.warmup}s warmup + {args.seconds}s", flush=True)
                with (output / f"{name}.log").open("w") as log:
                    result = subprocess.run([str(executable)], cwd=work, env=env, stdout=log,
                                            stderr=subprocess.STDOUT, timeout=args.seconds + args.warmup + 180)
                if result.returncode or not report.exists():
                    raise SystemExit(f"FAIL {name}: exit={result.returncode}; see log")
            metrics = json.loads(report.read_text())["metrics"]
            frame = metrics["frame.interval"]
            summary = {"frame": {k: v for k, v in frame.items() if not k.startswith("samples")},
                       "events": {k: {a: b for a, b in v.items() if not a.startswith("samples")} for k, v in metrics.items() if k.startswith("event.")}}
            (output / f"{name}-summary.json").write_text(json.dumps(summary, indent=2))
            print(f"{name}: p95={frame['p95_ms']:.2f}ms p99={frame['p99_ms']:.2f}ms max={frame['max_ms']:.2f}ms >100={frame['over_100ms']}", flush=True)


if __name__ == "__main__":
    main()
