#!/usr/bin/env python3
"""Short, isolated Guipper -> SDK peer -> Guipper NDI video smoke test."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, default=ROOT / 'bin/Guipper')
    parser.add_argument('--peer', type=Path, required=True)
    parser.add_argument('--log-dir', type=Path, default=ROOT / 'dist/ndi-test')
    parser.add_argument('--screenshot', type=Path)
    args = parser.parse_args()
    args.log_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='guipper-ndi-test-') as folder:
        work = Path(folder)
        shutil.copy2(args.binary, work / 'Guipper')
        shutil.copytree(ROOT / 'bin/data', work / 'data')
        env = {k: v for k, v in os.environ.items()
               if not k.startswith('GUIPPER_') and k not in ('APPIMAGE', 'APPDIR')}
        suffix = uuid.uuid4().hex[:8]
        source, reply = 'Guipper-test-' + suffix, 'Guipper-return-' + suffix
        env.update(GUIPPER_USER_ROOT=str(work / 'profile'),
                   GUIPPER_PERSISTENCE_TEST='ndi_loopback',
                   GUIPPER_NDI_TEST_SOURCE=source, GUIPPER_NDI_TEST_REPLY=reply)
        if args.screenshot:
            args.screenshot.parent.mkdir(parents=True, exist_ok=True)
            env['GUIPPER_NDI_TEST_SHOT'] = str(args.screenshot.resolve())
        with (args.log_dir / 'peer.log').open('w') as peer_log, (args.log_dir / 'guipper.log').open('w') as app_log:
            peer = subprocess.Popen([str(args.peer.resolve()), source, reply],
                                    stdout=peer_log, stderr=subprocess.STDOUT)
            try:
                result = subprocess.run([str(work / 'Guipper')], cwd=work, env=env,
                                        stdout=app_log, stderr=subprocess.STDOUT, timeout=25)
            finally:
                if peer.poll() is None:
                    peer.terminate()
                try:
                    peer.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    peer.kill()
                    peer.wait()
        text = (args.log_dir / 'guipper.log').read_text(errors='replace')
        for line in text.splitlines():
            if 'ndi-test' in line:
                print(line)
        print((args.log_dir / 'peer.log').read_text(errors='replace').strip())
        passed = result.returncode == 0 and peer.returncode == 0 and 'passed=1' in text
        print('PASS' if passed else 'FAIL', '— logs:', args.log_dir)
        return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
