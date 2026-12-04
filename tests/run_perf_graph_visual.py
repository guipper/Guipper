#!/usr/bin/env python3
"""Deterministic graph/CUE/feedback pixels, optionally compared with a baseline.

Both binaries must contain the identical perf_graph_visual native regression.
Runs use copied assets and isolated profiles. The fixture shaders do not read
wall-clock time, random values, input devices, or the application's frame clock.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def run(binary, work):
    work.mkdir(parents=True, exist_ok=False)
    local_binary = work / binary.name
    shutil.copy2(binary, local_binary)
    shutil.copytree(ROOT / 'bin' / 'data', work / 'data')
    for dependency in binary.parent.iterdir():
        if dependency.is_file() and (dependency.suffix.lower() == '.dll' or '.so' in dependency.name):
            shutil.copy2(dependency, work / dependency.name)
    env = dict(os.environ)
    for key in list(env):
        if key.startswith('GUIPPER_') or key in ('APPIMAGE', 'APPDIR'):
            env.pop(key)
    env.update(GUIPPER_PERSISTENCE_TEST='perf_graph_visual',
               GUIPPER_USER_ROOT=str(work / 'profile'))
    with (work / 'run.log').open('w') as log:
        result = subprocess.run([str(local_binary)], cwd=work, env=env,
                                stdout=log, stderr=subprocess.STDOUT, timeout=180)
    artifact = work / 'data' / 'perf-graph-visual'
    report_file = artifact / 'report.json'
    if not report_file.is_file():
        raise RuntimeError(f'No native report from {binary}; see {work / "run.log"}')
    report = json.loads(report_file.read_text())
    if result.returncode or not report.get('passed'):
        raise RuntimeError(f'Native regression failed: {report.get("failures")}; see {work / "run.log"}')
    return artifact, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, default=ROOT / 'bin' / ('Guipper.exe' if os.name == 'nt' else 'Guipper'))
    parser.add_argument('--baseline', type=Path)
    parser.add_argument('--output', type=Path, default=ROOT / 'dist' / 'perf-graph-visual')
    args = parser.parse_args()
    output = args.output.resolve()
    if output.exists():
        parser.error('--output must be a new directory; existing reports are preserved')
    output.mkdir(parents=True)
    try:
        current, current_report = run(args.binary.resolve(), output / 'optimized')
        comparison = {'passed': True, 'comparison': 'native CPU reference and feedback sequence',
                      'images': current_report['images']}
        if args.baseline:
            baseline, baseline_report = run(args.baseline.resolve(), output / 'baseline')
            if baseline_report['images'] != current_report['images']:
                raise RuntimeError('Baseline and optimized image lists differ')
            differences = {}
            for image in current_report['images']:
                before = (baseline / (image + '.rgba')).read_bytes()
                after = (current / (image + '.rgba')).read_bytes()
                if len(before) != len(after):
                    raise RuntimeError(f'Dimensions differ: {image}')
                maximum = max((abs(a - b) for a, b in zip(before, after)), default=0)
                differences[image] = maximum
                if maximum > 1:
                    raise RuntimeError(f'{image}: maximum channel difference {maximum}, allowed 1')
            if baseline_report['feedback_red'] != current_report['feedback_red']:
                raise RuntimeError('Feedback progression differs from baseline')
            comparison.update(comparison='baseline versus optimized', maximum_channel_differences=differences)
        (output / 'comparison.json').write_text(json.dumps(comparison, indent=2) + '\n')
    except (RuntimeError, subprocess.TimeoutExpired) as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1
    print(f'PASS: graph pixels, alpha and continuous feedback. Artifacts: {output}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
