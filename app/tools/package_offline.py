"""Add optional VCSL archives beside the regular app for offline media."""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

from package_assets import sha256
from package_source import release, root


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('archive', type=Path)
    parser.add_argument('--libraries', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    name = args.archive.stem
    mac = name == f'Hwaddoru-{release}-macOS'
    if not mac and name != f'Hwaddoru-{release}-Windows-x64':
        parser.error('Use the regular macOS or Windows x64 ZIP for this release')
    if mac and sys.platform != 'darwin':
        parser.error('Verify the macOS bundle on a Mac')
    args.output.mkdir(parents=True, exist_ok=True)
    target = args.output / (name + '-Offline.zip')
    if target.exists():
        raise FileExistsError(target)
    header = (root / 'app/Source/LibraryParts.h').read_text(encoding='utf-8')
    entries = re.findall(r'\{"vcsl",\{"(Hwaddoru-vcsl-[\w-]+\.zip)",(\d+)LL,\d+LL,"([0-9a-f]{64})"', header)
    if len(entries) != 13 or len({n for n, _, _ in entries}) != 13:
        raise ValueError('Missing VCSL manifest')
    # Preserve permissions, signatures and compressed app bytes. Verify the app
    # outside synced folders, which may attach Finder metadata to .app bundles.
    with tempfile.TemporaryDirectory(dir=args.output) as temp:
        stage = Path(temp) / target.name
        shutil.copyfile(args.archive, stage)
        with zipfile.ZipFile(stage, 'a', allowZip64=True) as package:
            apps = set()
            for item in package.infolist():
                parts = item.filename.split('/')
                if (not item.filename.startswith(name + '/') or '..' in parts
                        or '\\' in item.filename or ':' in item.filename or item.external_attr >> 28 == 10
                        or item.filename.startswith(name + '/libraries/')):
                    raise ValueError(item.filename)
                if parts[1].lower().endswith(('.app', '.exe')):
                    apps.add(parts[1])
            if apps != {'Hwaddoru.app' if mac else 'Hwaddoru.exe'}:
                raise ValueError('Expected a single Hwaddoru application')
            if mac:
                with tempfile.TemporaryDirectory() as check:
                    subprocess.run(['/usr/bin/ditto','-x','-k',stage,check],check=True)
                    subprocess.run(['codesign','--verify','--deep','--strict',Path(check)/name/'Hwaddoru.app'],check=True)
            else:
                manifest = json.loads(package.read(name + '/SHA256.json'))
                if 'Hwaddoru.exe' not in manifest:
                    raise ValueError('Missing Hwaddoru.exe in manifest')
                for file, digest in manifest.items():
                    with package.open(name + '/' + file) as stream:
                        if sha256(stream) != digest:
                            raise ValueError(file)
            for filename, size, digest in entries:
                part = args.libraries / filename
                if part.is_symlink() or part.stat().st_size != int(size):
                    raise ValueError(part)
                package.write(part, name + '/libraries/' + filename, compress_type=zipfile.ZIP_STORED)
        with zipfile.ZipFile(stage) as package:
            for filename, size, digest in entries:
                with package.open(name + '/libraries/' + filename) as stream:
                    if sha256(stream) != digest:
                        raise ValueError(f'Invalid VCSL part: {filename}')
        stage.rename(target)
    print(target, target.stat().st_size, 'bytes, 13 VCSL parts verified')


if __name__ == '__main__':
    main()
