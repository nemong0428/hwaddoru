"""Compile the bundled SFZ maps and their referenced PCM into portable, seekable banks."""
import argparse
import json
import re
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / 'work'
LIBS = {
    'salamander': WORK / 'piano-assets/Salamander',
    'vcsl': WORK / 'library-assets/VCSL',
    'vsco2': WORK / 'library-assets/VSCO2',
}
DEFAULT = {'salamander': 'SalamanderGrandPianoV3', 'vcsl': 'Concert Harp', 'vsco2': 'ViolinEnsSusVib'}
OVERLAY = WORK / 'library-assets/VCSL-fix'
TOKEN = re.compile(r'<(\w+)>|(\b\w+)\s*=\s*([^\r\n]*?)(?=\s+\w+\s*=|\s*<|\r?$)', re.M)


def resolve(root, relative):
    if root == LIBS['vcsl'] and (OVERLAY / relative).is_file():
        return OVERLAY / relative
    return root / relative


def parse_sfz(path):
    # These fixed upstream versions use control/global/group/region and no includes.
    text = re.sub(r'//[^\n]*', '', path.read_text(encoding='utf-8-sig'))
    control, global_ops, group, current = {}, {}, {}, {}
    section = ''
    for match in TOKEN.finditer(text):
        if not match[1]:
            current[match[2]] = match[3].strip().replace('\\', '/')
            continue
        if section == 'region':
            yield current
        section = match[1]
        if section == 'control':
            current = control
        elif section == 'global':
            current = global_ops = {}
            group = {}
        elif section == 'group':
            current = group = {}
        elif section == 'region':
            current = {**control, **global_ops, **group}
        else:
            raise ValueError(f'{path}: unsupported SFZ section {section}')
    if section == 'region':
        yield current


def midi(value):
    if re.fullmatch(r'-?\d+', value):
        return int(value)
    note, sharp, octave = re.fullmatch(r'([a-g])(#?)(-?\d+)', value.lower()).groups()
    return 12 * (int(octave) + 1) + 'c d ef g a b'.index(note) + bool(sharp)


def read_wave(path):
    if path.suffix.lower() != '.wav':
        # Decode the 24 legacy gong and chime samples once at build time.
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder) / 'legacy.wav'
            subprocess.run(['ffmpeg', '-loglevel', 'error', '-i', path, '-c:a', 'pcm_s24le', target], check=True)
            return read_wave(target)
    with path.open('rb') as stream:
        riff, _, wave = struct.unpack('<4sI4s', stream.read(12))
        assert (riff, wave) == (b'RIFF', b'WAVE'), path
        while header := stream.read(8):
            kind, size = struct.unpack('<4sI', header)
            if kind == b'fmt ':
                codec, channels, rate, _, stride, bits = struct.unpack('<HHIIHH', stream.read(16))
                size -= 16
                if codec == 0xfffe and size >= 24:
                    extension = stream.read(24)
                    codec = struct.unpack_from('<I', extension, 8)[0]
                    size -= 24
                assert codec == 1 and channels in (1, 2) and bits in (16, 24), path
                assert stride == channels * bits // 8 and 8000 <= rate <= 192000
            if kind == b'data':
                pcm = stream.read(size)
                assert len(pcm) == size and size % stride == 0 and size > stride, path
                return pcm, rate, channels, bits, size // stride
            stream.seek(size + size % 2, 1)
    raise ValueError(f'Audio data missing in {path}')


class BankWriter:
    def __init__(self, folder, library):
        self.folder, self.library = folder, library
        self.index, self.bank, self.stream = {}, -1, None

    def store(self, path):
        if path in self.index:
            return self.index[path]
        pcm, rate, channels, bits, frames = read_wave(path)
        if self.stream is None or self.stream.tell() + len(pcm) > 512 * 1024 * 1024:
            if self.stream:
                self.stream.close()
            self.bank += 1
            self.stream = (self.folder / f'{self.library}-{self.bank}.pcm').open('wb')
        info = dict(bank=self.bank, start=self.stream.tell(), rate=rate, channels=channels,
                    bits=bits, frames=frames)
        self.stream.write(pcm)
        self.index[path] = info
        return info


def patch_name(library, relative):
    name = relative.stem
    if library == 'salamander':
        return 'Yamaha C5', 'Retuned' if name.endswith('Retuned') else 'Natural'
    if library == 'vcsl':
        group = {'Aerophones': 'Winds', 'Chordophones': 'Strings & Keys', 'Electrophones': 'Synths',
                 'Idiophones': 'Mallets & Percussion', 'Membranophones': 'Drums'}[relative.parts[0]]
        return group, name
    # Expand upstream filenames for search and display. Patch IDs stay independent of these labels.
    prefixes = {
        'SViolin': 'Solo Violin', 'ViolinEns': 'Violin Section', 'ViolaEns': 'Viola Section',
        'CelloEns': 'Cello Section', 'Contrabass': 'Contrabass', 'FHorn': 'French Horn',
        'GM-StylePerc': 'GM Percussion', 'VSUpright1': 'Upright Piano 1', 'UprightPiano': 'Upright Piano',
        'TubularBells': 'Tubular Bells', 'Bassoon': 'Bassoon', 'Clarinet': 'Clarinet', 'Flute': 'Flute',
        'Oboe': 'Oboe', 'Piccolo': 'Piccolo', 'Trombone': 'Trombone', 'Trumpet': 'Trumpet',
        'Tuba': 'Tuba', 'Organ': 'Organ', 'Timpani': 'Timpani',
    }
    suffixes = {'-KS': 'Keyswitch', 'Pizz': 'Pizzicato', 'Spic': 'Spiccato', 'Trem': 'Tremolo',
                'Stac': 'Staccato', 'Vib': 'Vibrato', 'Sus': 'Sustain', 'SusVib': 'Sustain Vibrato',
                'SusNV': 'Sustain Non-Vibrato', 'SusVB': 'Sustain Vibrato', 'ExpVib': 'Expressive Vibrato',
                'StraightMuteSus': 'Straight Mute Sustain', 'HarmonMuteSus': 'Harmon Mute Sustain',
                'QuietPedal': 'Quiet Pedal', 'LoudPedal': 'Loud Pedal'}
    prefix = next((key for key in prefixes if name.startswith(key)), name)
    tail = name[len(prefix):]
    quiet = tail.endswith('-Quiet')
    tail = tail.removesuffix('-Quiet')
    label = prefixes.get(prefix, prefix)
    if tail:
        label += ' - ' + suffixes.get(tail, tail)
    if quiet:
        label += ' (Quiet)'
    if prefix in ('SViolin', 'ViolinEns', 'ViolaEns', 'CelloEns', 'Contrabass', 'Harp'):
        group = 'Strings'
    elif prefix in ('Flute', 'Oboe', 'Piccolo', 'Bassoon', 'Clarinet'):
        group = 'Woodwinds'
    elif prefix in ('Trombone', 'Trumpet', 'Tuba', 'FHorn'):
        group = 'Brass'
    elif prefix in ('Organ', 'UprightPiano', 'VSUpright1'):
        group = 'Keys'
    else:
        group = 'Percussion'
    return group, label


def compile_patch(writer, root, relative):
    group, name = patch_name(writer.library, relative)
    regions, switches = [], {}
    default = -1
    for source in parse_sfz(resolve(root, relative)):
        sample = source.pop('sample')
        path = relative.parent / source.pop('default_path', '') / sample
        if path.is_absolute() or '..' in path.parts:
            raise ValueError(f'Invalid sample path {path}')
        info = writer.store(resolve(root, path))
        # Two isolated gaps in the original velocity and round-robin maps.
        if sample.startswith('Legacy Toms/tenor_higher/tenorH_mp_rr'):
            source['lovel'] = '60'
        if relative.name == 'GM-StylePerc.sfz' and sample.startswith('bassdrum_rub'):
            source['seq_length'] = '1'
        if 'sw_last' in source:
            key = midi(source['sw_last'])
            switches[key] = re.sub(r'^[A-G]#?\d+\s+', '', source['sw_label'])
            if default == -1:
                default = midi(source.get('sw_default', source['sw_last']))
        region = dict(info)
        for key, value in source.items():
            if key in ('sw_default', 'sw_label', 'sw_lokey', 'sw_hikey', 'group_label', 'ampeg_dynamic'):
                continue
            if key in ('lokey', 'hikey', 'pitch_keycenter', 'sw_last'):
                region[key] = midi(value)
            elif key == 'trigger':
                region['release'] = value == 'release'
            else:
                region[key] = float(value)
        assert 0 <= region.get('offset', 0) < region['frames'], path
        regions.append(region)
    attacks = [r for r in regions if 'on_locc64' not in r and not r.get('release')]
    low = min(r['lokey'] for r in attacks)
    high = max(r['hikey'] for r in attacks)
    playable = [r for r in attacks if r.get('sw_last', default) == default and
                r.get('lovel', 0) <= 100 <= r.get('hivel', 127) and r.get('locc64', 0) == 0 and
                r.get('seq_position', 1) == 1]
    preview = min((max(r['lokey'], min(60, r['hikey'])) for r in playable), key=lambda k: abs(k-60))
    return dict(id=relative.as_posix(), name=name, group=group, low=low, high=high, preview=preview,
                switches=switches, defaultSwitch=default, regions=regions)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--output', type=Path, default=WORK / 'sampler-040/SampleLibraries')
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as staging:
        folder = Path(staging) / 'SampleLibraries'
        folder.mkdir()
        catalog = {}
        for library, root in LIBS.items():
            files = sorted((f.relative_to(root) for f in root.rglob('*.sfz')),
                           key=lambda f: (f.stem != DEFAULT[library], f.as_posix()))
            assert len(files) == {'salamander': 2, 'vcsl': 183, 'vsco2': 75}[library], root
            writer = BankWriter(folder, library)
            catalog[library] = [compile_patch(writer, root, file) for file in files]
            writer.stream.close()
            print(library, len(files), 'patches,', len(writer.index), 'samples,',
                  sum(len(p['regions']) for p in catalog[library]), 'regions', flush=True)
        (folder / 'catalog.json').write_text(json.dumps(catalog, separators=(',', ':')), encoding='utf-8')
        credits = folder / 'Licenses'
        credits.mkdir()
        for name in ('NOTICE.txt', 'CC-BY-3.0.txt', 'README'):
            shutil.copyfile(LIBS['salamander'] / name, credits / ('Salamander-' + name))
        shutil.copyfile(LIBS['vsco2'] / 'LICENSE', credits / 'Versilian-CC0.txt')
        for key in ('vcsl', 'vsco2'):
            shutil.copyfile(LIBS[key] / 'README.md', credits / (key + '.md'))
        if args.output.exists():
            raise FileExistsError(f'Choose an empty output path with --output: {args.output}')
        folder.rename(args.output)


if __name__ == '__main__':
    main()
