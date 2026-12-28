"""Check the sample banks and write release ZIPs that are read back before publishing."""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess
import sys
import tempfile
import zipfile

BANKS = Path(__file__).resolve().parents[2] / 'work/sampler-040/SampleLibraries'


SAMPLE_NOTICES = ('Salamander-NOTICE.txt', 'Salamander-CC-BY-3.0.txt', 'Salamander-README',
                  'Versilian-CC0.txt', 'vcsl.md', 'vsco2.md')


def validate_samples(banks=BANKS):
    catalog = json.loads((banks / 'catalog.json').read_text(encoding='utf-8'))
    if set(catalog) != {'salamander', 'vcsl', 'vsco2'}:
        raise ValueError('Incomplete instrument catalog')
    sizes = {}
    for library, patches in catalog.items():
        if not patches:
            raise ValueError(f'No patches for {library}')
        for patch in patches:
            if not patch['regions']:
                raise ValueError(f'Empty sample patch for {library}')
            for region in patch['regions']:
                if (not all(type(region[k]) is int and region[k] >= 0 for k in ('bank', 'start', 'frames'))
                        or not region['frames'] or region['channels'] not in (1, 2) or region['bits'] not in (16, 24)):
                    raise ValueError(f'Invalid sample region for {library}')
                filename = f"{library}-{region['bank']}.pcm"
                end = region['start'] + region['frames'] * region['channels'] * region['bits'] // 8
                sizes[filename] = max(sizes.get(filename, 0), end)
    actual = {p.name: p.stat().st_size for p in banks.glob('*.pcm')}
    if actual != sizes:
        raise ValueError('PCM bank sizes do not match catalog.json')
    for name in SAMPLE_NOTICES:
        if not (banks / 'Licenses' / name).stat().st_size:
            raise ValueError(f'Empty sample credit file {name}')

    allowed = {'catalog.json', *sizes, *(f'Licenses/{n}' for n in SAMPLE_NOTICES)}
    for path in banks.rglob('*'):
        if path.is_symlink() or (path.is_file() and path.name != '.DS_Store'
                                 and path.relative_to(banks).as_posix() not in allowed):
            raise ValueError(f'Unreviewed file in sample banks: {path}')
    return sizes


def sha256(stream):
    digest = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b''):
        digest.update(block)
    return digest.hexdigest()


def write_manifest(folder):
    hashes = {}
    for path in sorted(folder.rglob('*')):
        if path.is_file() and path != folder / 'SHA256.json':
            with path.open('rb') as stream:
                hashes[path.relative_to(folder).as_posix()] = sha256(stream)
    (folder / 'SHA256.json').write_text(json.dumps(hashes, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    return hashes


def package_release(folder, out, manifest=None, *, keep_unpacked=True, verify_archive=None):
    """Publish only after reading every ZIP member back and checking its CRC."""
    out.mkdir(parents=True, exist_ok=True)
    archive = out / (folder.name + '.zip')
    # Stream the large archive outside the synced output tree when the temp
    # volume matches. Publish only a validated, complete file by atomic rename.
    temp_root = Path(tempfile.gettempdir())
    if temp_root.stat().st_dev != out.stat().st_dev:
        temp_root = out
    with tempfile.TemporaryDirectory(dir=temp_root, prefix='.pack-') as tmp:
        staged = Path(tmp) / archive.name
        with zipfile.ZipFile(staged, 'w', zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as package:
            for path in sorted(folder.rglob('*')):
                if path.is_symlink():
                    raise ValueError(f'Unexpected symbolic link in release: {path}')
                if path.is_file():
                    package.write(path, path.relative_to(folder.parent).as_posix())
        print('Checking ZIP contents', flush=True)
        with zipfile.ZipFile(staged) as package:
            if manifest is None:
                bad = package.testzip()
                if bad:
                    raise ValueError(f'ZIP CRC failed for {bad}')
            else:
                # Reading each member through EOF checks the CRC and SHA-256 in one pass.
                if json.loads(package.read(folder.name + '/SHA256.json')) != manifest:
                    raise ValueError('Archive manifest mismatch')
                included = manifest.keys() | {'SHA256.json'}
                if set(package.namelist()) != {folder.name + '/' + name for name in included}:
                    raise ValueError('ZIP file inventory does not match its manifest')
                for name, expected in manifest.items():
                    with package.open(folder.name + '/' + name) as stream:
                        if sha256(stream) != expected:
                            raise ValueError(f'ZIP SHA-256 failed for {name}')
        if verify_archive is not None:
            verify_archive(staged)
        if keep_unpacked:
            target = out / folder.name
            if not target.exists():
                shutil.move(folder, target)
            elif sys.platform == 'darwin':
                # Merge a repeat build into its own versioned directory, retaining user files.
                subprocess.run(['/bin/cp', '-cR', str(folder) + '/', target], check=True)
            else:
                shutil.copytree(folder, target, dirs_exist_ok=True)
        staged.replace(archive)
    return archive
