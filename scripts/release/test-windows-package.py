#!/usr/bin/env python3
"""Check the actual installer payload without claiming a GPU/hardware test."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('installer', 'stage', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    target = args.output.resolve()
    if target.exists():
        raise ValueError('Use a fresh installation directory')
    subprocess.run([str(args.installer.resolve()), '/VERYSILENT', '/SUPPRESSMSGBOXES',
                    '/NORESTART', '/NOICONS', '/DIR=' + str(target)], check=True, timeout=120)
    count = 0
    for source in args.stage.rglob('*'):
        if not source.is_file() or source.name == 'WINDOWS-RUNTIME-VERIFIED':
            continue
        installed = target / source.relative_to(args.stage)
        if not installed.is_file() or hashlib.sha256(source.read_bytes()).digest() != hashlib.sha256(installed.read_bytes()).digest():
            raise ValueError('Installer payload differs: ' + str(source.relative_to(args.stage)))
        count += 1
    subprocess.run([str(target / 'unins000.exe'), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'],
                   check=True, timeout=60)
    report = {'installation': 'PASS', 'payload_files_verified': count,
              'uninstall': 'PASS', 'graphics_and_external_hardware': 'pending'}
    print(json.dumps(report))


if __name__ == '__main__':
    main()
