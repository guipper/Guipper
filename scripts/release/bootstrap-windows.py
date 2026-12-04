#!/usr/bin/env python3
"""Prepare the pinned Windows SDK on a disposable GitHub-hosted runner."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath, PureWindowsPath
import shutil
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[2]


def sha256(path):
    with path.open('rb') as source:
        return hashlib.file_digest(source, 'sha256').hexdigest()


def download(name, item, cache):
    suffix = '.exe' if name == 'previous_runtime' else '.zip'
    destination = cache / (name + suffix)
    if destination.is_file() and sha256(destination) == item['sha256']:
        return destination
    partial = destination.with_suffix(suffix + '.part')
    subprocess.run(['curl', '--fail', '--location', '--retry', '2',
                    '--connect-timeout', '30', '--max-time', '600',
                    '--silent', '--show-error', item['url'], '-o', str(partial)], check=True)
    if sha256(partial) != item['sha256']:
        raise ValueError('Download hash mismatch: ' + name)
    partial.replace(destination)
    return destination


def extract(archive, destination, prefix, allowed=None):
    with zipfile.ZipFile(archive) as source:
        for entry in source.infolist():
            if entry.is_dir() or not entry.filename.startswith(prefix):
                continue
            relative = PurePosixPath(entry.filename[len(prefix):])
            if relative.is_absolute() or '..' in relative.parts or ':' in str(relative) or '\\' in str(relative):
                raise ValueError('Unsafe archive path: ' + entry.filename)
            if allowed and relative.parts[0] not in allowed:
                continue
            target = destination.joinpath(*relative.parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            with source.open(entry) as content, target.open('wb') as output:
                shutil.copyfileobj(content, output)


def verify_addons(sdk):
    lock = json.loads((ROOT / 'release/dependencies-windows.lock.json').read_text())
    for name, expected in lock['addons'].items():
        base = sdk / 'addons' / name
        digest = hashlib.sha256()
        # Match Windows Path ordering even when inspecting the SDK on Linux.
        for file in sorted(base.rglob('*'), key=lambda p: PureWindowsPath(p.relative_to(base).as_posix())):
            relative = file.relative_to(base)
            if file.is_file() and (relative.parts[0] in ('src', 'libs') or relative.as_posix() == 'addon_config.mk') and file.suffix not in ('.o', '.obj', '.log'):
                digest.update(relative.as_posix().encode() + b'\0' + file.read_bytes() + b'\0')
        if digest.hexdigest() != expected['sha256_tree']:
            raise ValueError('SDK tree differs from Windows lock: ' + name)


def prepare_runtime(installer, runtime):
    """Recover only the already reviewed DLLs/notices from the immutable beta.7."""
    previous = runtime.parent / 'previous-windows-runtime'
    if previous.exists() or runtime.exists():
        raise ValueError('Use fresh runtime and extraction directories')
    subprocess.run([str(installer), '/VERYSILENT', '/SUPPRESSMSGBOXES',
                    '/NORESTART', '/NOICONS', '/DIR=' + str(previous)],
                   check=True, timeout=120)
    manifest = json.loads((ROOT / 'release/windows-runtime.json').read_text())
    notices = previous / 'licenses/windows-runtime'
    copies = []
    for item in manifest['files']:
        copies.append((previous / Path(item['path']).name, item['path'], item['sha256']))
        copies.append((notices / (Path(item['path']).name.lower() + '.txt'), item['notice'], item['notice_sha256']))
    for index, item in enumerate(manifest['sdk_notices']):
        copies.append((notices / ('sdk-' + str(index) + '-' + Path(item['path']).name), item['path'], item['sha256']))
    for source, relative, digest in copies:
        if not source.is_file() or sha256(source) != digest:
            raise ValueError('Previously published runtime differs: ' + relative)
        target = runtime / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
    uninstaller = previous / 'unins000.exe'
    subprocess.run([str(uninstaller), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'],
                   check=True, timeout=60)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--of-root', type=Path, required=True)
    parser.add_argument('--cache', type=Path, required=True)
    parser.add_argument('--sdk-only', action='store_true')
    args = parser.parse_args()
    sdk, cache = args.of_root.resolve(), args.cache.resolve()
    cache.mkdir(parents=True, exist_ok=True)
    lock = json.loads((ROOT / 'release/windows-build.lock.json').read_text())
    destinations = {'openframeworks': sdk, 'ofxNDI': sdk / 'addons/ofxNDI',
                    'ofxMidi': sdk / 'addons/ofxMidi', 'WinSparkle': sdk / 'WinSparkle'}
    for name, destination in destinations.items():
        item = lock[name]
        archive = download(name, item, cache)
        allowed = {'libs', 'addons', 'scripts', 'LICENSE.md'} if name == 'openframeworks' else None
        extract(archive, destination, item['prefix'], allowed)
        print('Verified and extracted ' + name, flush=True)
    verify_addons(sdk)
    if not args.sdk_only:
        if sys.platform != 'win32':
            raise ValueError('Runtime extraction requires Windows; use --sdk-only for inspection')
        prepare_runtime(download('previous_runtime', lock['previous_runtime'], cache), sdk / 'windows-runtime')
    print('Pinned Windows dependencies verified', flush=True)


if __name__ == '__main__':
    main()
