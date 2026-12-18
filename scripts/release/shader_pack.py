"""Package the standalone library for installations that only shipped demos."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from shader_library import safe_path

FOLDERS = {'generative', 'imageprocessing', 'blending', 'contrib'}


def pack(stage, output):
    # Ship the same reviewed bytes as the installer, never scan a user's profile.
    manifest = json.loads((stage / 'ASSETS.json').read_text(encoding='utf-8'))
    files = {}
    names = set()
    for asset in manifest['assets']:
        name = asset['path']
        parts = PurePosixPath(name).parts
        if len(parts) != 3 or parts[0] != 'shaders' or parts[1] not in FOLDERS:
            continue
        if not safe_path(name) or name.casefold() in names:
            raise ValueError('Invalid Windows shader path: ' + name)
        source = stage / 'data' / name
        content = source.read_bytes()
        if hashlib.sha256(content).hexdigest() != asset['sha256']:
            raise ValueError('Shader differs from the release manifest: ' + name)
        names.add(name.casefold())
        files[name] = content
    if 'shaders/imageprocessing/transform.frag' not in files:
        raise ValueError('Incomplete shader library: missing Transform')
    for name in ('LICENSE.txt', 'THIRD_PARTY.md'):
        files[name] = (stage / name).read_bytes()
    with ZipFile(output, 'x') as archive:
        for name, content in sorted(files.items()):
            info = ZipInfo(name)
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            archive.writestr(info, content, compress_type=ZIP_DEFLATED)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    pack(args.stage, args.output)
