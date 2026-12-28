"""Pack the sample banks into release-sized ZIPs and record them in SamplePacks.h.

GitHub refuses release files of 2 GiB or more. The packs are platform independent and
stay attached to one release, so they are only rebuilt when the banks themselves change.
"""
from pathlib import Path
import argparse
import zipfile
from concurrent.futures import ThreadPoolExecutor
from package_assets import BANKS, sha256, validate_samples

LIMIT = 2 * 1024 ** 3
HEADER = Path(__file__).resolve().parents[1] / 'Source/SamplePacks.h'


def groups(count):
    """Balance the packs by size. The catalogue and the credits travel in the first one."""
    sizes = validate_samples(BANKS)
    if not 1 <= count <= len(sizes):
        raise ValueError('Need between one pack and one pack per PCM bank')
    files = sorted(p for p in BANKS.rglob('*') if p.is_file() and p.name != '.DS_Store')
    if any(p.is_symlink() for p in files):
        raise ValueError('Unexpected sample link')
    packs = [[p for p in files if p.suffix != '.pcm']] + [[] for _ in range(count - 1)]
    for bank in sorted((p for p in files if p.suffix == '.pcm'), key=lambda p: (-p.stat().st_size, p.name)):
        min(packs, key=lambda pack: sum(p.stat().st_size for p in pack)).append(bank)
    return packs


def write(target, files):
    partial = target.with_suffix('.partial')
    with zipfile.ZipFile(partial, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as package:
        for path in sorted(files):
            # A fixed date keeps the same banks byte for byte identical.
            info = zipfile.ZipInfo('SampleLibraries/' + path.relative_to(BANKS).as_posix(), (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            with path.open('rb') as source, package.open(info, 'w') as out:
                while block := source.read(1 << 20):
                    out.write(block)
    if partial.stat().st_size >= LIMIT:
        raise ValueError(f'{target.name} is too large for a GitHub release')
    with zipfile.ZipFile(partial) as package:
        for path in files:
            with package.open('SampleLibraries/' + path.relative_to(BANKS).as_posix()) as packed, path.open('rb') as source:
                if sha256(packed) != sha256(source):
                    raise ValueError(f'Damaged entry {path.name}')
    partial.replace(target)
    with target.open('rb') as stream:
        return target.name, target.stat().st_size, sum(p.stat().st_size for p in files), sha256(stream)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--output', type=Path, default=Path(__file__).resolve().parents[2] / 'outputs')
    parser.add_argument('--parts', type=int, default=4)
    args = parser.parse_args()
    packs = groups(args.parts)
    args.output.mkdir(parents=True, exist_ok=True)
    targets = [args.output / f'Hwaddoru-Samples-{i}.zip' for i in range(1, args.parts + 1)]
    for target in targets:
        if target.exists():
            raise FileExistsError(target)
    with ThreadPoolExecutor(2) as pool:
        results = list(pool.map(write, targets, packs))
    text = HEADER.read_text(encoding='utf-8')
    start, end = text.index('samplePacks[]={') + len('samplePacks[]={'), text.index('\n};')
    rows = ''.join(f'\n    {{"{n}",{size}LL,{unpacked}LL,\n     "{digest}"}},' for n, size, unpacked, digest in results)
    HEADER.write_text(text[:start] + rows + text[end:], encoding='utf-8')
    for row in results:
        print(*row)


if __name__ == '__main__':
    main()
