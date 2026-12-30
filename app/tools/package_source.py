"""Bundle corresponding source without compiler tools or external plug-in binaries."""
from pathlib import Path, PurePosixPath
import argparse
import re
import shutil
import stat
import tempfile
import unicodedata
import zipfile
# Packaging is offline and must never import the dependency downloader.
FILTER_REL = 'Source/DSP/DspUtils.h'
SANA_FILTER = Path(__file__).resolve().parents[1] / 'ThirdParty/Hwaddoru-SANA-DspUtils.h'

root = Path(__file__).resolve().parents[2]
release = re.search(r'set\(HWADDORU_RELEASE "([^"]+)"\)', (root / 'app/CMakeLists.txt').read_text(encoding='utf-8')).group(1)
VIAL_ROOT = Path('work/release-080/plugins/vial-build')
VIAL_SOURCE = 'Vial-1.0.6-source.zip'
EXCLUDED = ('.app', '.dmg', '.pkg', '.dll', '.vst', '.vst3', '.component', '.sem',
            '.vstpreset', '.aupreset', '.vital', '.vitalbank', '.zip', '.p12', '.pem', '.key')


def add_dependencies(parser):
    parser.add_argument('--deps', type=Path, default=root / 'work/deps',
                        help='Folder containing JUCE and patched SANA_8BIT_VST')
    parser.add_argument('--vial-build', type=Path, default=root / VIAL_ROOT,
                        help='Vial build tree containing mac/, win/ and ' + VIAL_SOURCE)


def verify_sana(deps):
    # Only the replacement is cleared for our release. A private or outdated
    # dependency checkout must not put the upstream filter into the archive.
    current = deps / 'SANA_8BIT_VST' / FILTER_REL
    if current.read_bytes() != SANA_FILTER.read_bytes():
        raise ValueError(f'Unexpected SANA filter at {current}. Prepare dependencies with fetch_deps.py.')


def vial_source(build):
    """Check the archive that travels inside both binary and source releases."""
    source = build / VIAL_SOURCE
    with zipfile.ZipFile(source) as archive:
        for required in ('BUILD-HWADDORU.txt', 'vial/LICENSE', 'vial/README.md', 'vial/fonts/LICENSE',
                         'CMakeLists.txt', 'configure.sh'):
            archive.getinfo(source.stem + '/' + required)
        for entry in archive.infolist():
            path = PurePosixPath(entry.filename)
            if (not path.parts or path.parts[0] != source.stem or '..' in path.parts or
                    '\\' in entry.filename or ':' in entry.filename or stat.S_ISLNK(entry.external_attr >> 16) or
                    any(part.lower().endswith(EXCLUDED + ('.exe', '.mp3', '.wav', '.mid', '.sf2')) or
                        part.startswith('.') for part in path.parts)):
                raise ValueError(f'Unexpected Vial source entry: {entry.filename}')
        if archive.testzip() is not None:
            raise ValueError(f'Damaged Vial source archive {source}')
    return source


def stage_vial_source(build, destination):
    shutil.copyfile(vial_source(build), destination / VIAL_SOURCE)
    license_path = destination / 'Licenses/Vial'
    license_path.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(destination / VIAL_SOURCE) as archive:
        for filename, target in (
                ('vial/LICENSE', 'LICENSE'), ('vial/README.md', 'README.md'),
                ('BUILD-HWADDORU.txt', 'BUILD-HWADDORU.txt'),
                ('vial/fonts/LICENSE', 'font-Apache-2.0.txt'),
                ('vial/third_party/kissfft/COPYING', 'kissfft-COPYING.txt'),
                ('vial/third_party/kissfft/LICENSES/BSD-3-Clause', 'kissfft-BSD-3-Clause.txt'),
                ('vial/third_party/concurrentqueue/LICENSE.md', 'concurrentqueue-LICENSE.md'),
                ('vial/third_party/JUCE/modules/juce_audio_processors/format_types/VST3_SDK/LICENSE.txt', 'VST3-SDK.txt')):
            (license_path / target).write_bytes(archive.read(Path(VIAL_SOURCE).stem + '/' + filename))
        # One header, three authors, all MIT. The text stands only in its comments.
        header = archive.read(Path(VIAL_SOURCE).stem + '/vial/third_party/json/json.h').decode('utf-8')
        others = [line.strip() for line in header.splitlines()
                  if 'Florian Loitsch.' in line or '@copyright' in line]
        if len(others) != 2 or 'Permission is hereby' not in header[:header.index('*/')]:
            raise ValueError('The notices in json.h have moved')
        (license_path / 'nlohmann-json-MIT.txt').write_text(
            header[:header.index('*/') + 3] + '\nParts of json.h, under the same MIT terms:\n' +
            '\n'.join(line.removeprefix('@copyright ') for line in others) + '\n', encoding='utf-8')


def add_tree(archive, base, target):
    """Only package the selected source trees. Reject private content before publishing."""
    if base.is_symlink() or not base.is_dir():
        raise ValueError(f'Missing or linked source directory: {base}')
    for path in sorted(base.rglob('*')):
        rel = path.relative_to(base)
        if any(part in ('.git', '__pycache__', '.DS_Store') or part.startswith('._') for part in rel.parts):
            continue
        if (path.is_symlink() or path.name.lower().endswith(EXCLUDED) or
                path.name.lower() in ('privateplugins', 'famisynth-ii', 'samplelibraries', '.env', '.aws', '.ssh')):
            raise ValueError(f'Unexpected item in source tree: {path}')
        if not path.is_file():
            continue
        if path.suffix.lower() in ('.exe', '.sf2', '.wav', '.pcm', '.mp3', '.mid', '.bank', '.gz', '.xz') and (
                (target / rel).as_posix() not in (
                    'app/Assets/Encoders/windows/lame.exe', 'app/Assets/GM/TimGM6mb.sf2',
                    'app/Guide/practice/Mozart-K265.mid', 'app/Guide/practice/Mozart-K265.mp3',
                    'app/Monginst/Resources/Monginst.bank.tar.xz', 'app/ThirdParty/lame_3.100.orig.tar.gz')):
            raise ValueError(f'Unreviewed release asset: {path}')
        # macOS returns decomposed Hangul. Windows looks up the exact spelling used by the build scripts.
        member = unicodedata.normalize('NFC', (Path('Hwaddoru-source') / target / rel).as_posix())
        if member in archive.NameToInfo:
            raise ValueError(f'Duplicate source name after Unicode normalization: {member}')
        archive.write(path, member)


def main():
    parser = argparse.ArgumentParser()
    add_dependencies(parser)
    parser.add_argument('--output', type=Path, default=root / 'outputs')
    args = parser.parse_args()
    deps = args.deps.resolve()
    verify_sana(deps)
    source = vial_source(args.vial_build)
    target = args.output.resolve() / f'Hwaddoru-{release}-source.zip'
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent, prefix='.source-') as tmp:
        staged = Path(tmp) / target.name
        with zipfile.ZipFile(staged, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
            for name in ('LICENSE', 'ADDITIONAL-TERMS.txt', 'README.md', 'dev-build.sh', '.gitignore', '.gitattributes'):
                z.write(root / name, Path('Hwaddoru-source') / name)
            for name in ('app', 'docs', '.github/workflows'):
                add_tree(z, root / name, Path(name))
            # JUCE examples and SANA PreBuilds include assets unrelated to this build.
            for library, dirs, files in (
                ('JUCE', ('modules', 'extras/Build'), ('CMakeLists.txt', 'LICENSE.md', 'README.md', 'JUCE.spdx.json')),
                ('SANA_8BIT_VST', ('Source',), ('LICENSE', 'README.md', 'CMakeLists.txt', 'SANA_8BIT_VST.jucer'))):
                dest = Path('work/deps') / library
                for directory in dirs:
                    add_tree(z, deps / library / directory, dest / directory)
                for name in files:
                    z.write(deps / library / name, Path('Hwaddoru-source') / dest / name)
            z.write(source, Path('Hwaddoru-source') / VIAL_ROOT / VIAL_SOURCE, compress_type=zipfile.ZIP_STORED)
        with zipfile.ZipFile(staged) as z:
            if z.testzip() is not None:
                raise ValueError('Source archive CRC failed')
        staged.replace(target)
    print(target)
    print(f'{target.stat().st_size/1_000_000:.1f} MB, ZIP CRCs verified')


if __name__ == '__main__':
    main()
