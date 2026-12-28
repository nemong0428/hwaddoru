"""Package the Windows x64 build. The sample banks are downloaded inside the application."""
from pathlib import Path
import argparse, shutil, struct, tempfile
from package_assets import package_release, write_manifest
from package_notices import refuse_vendor_files, release, root, stage_notices
from package_source import add_dependencies, stage_vial_source

parser=argparse.ArgumentParser()
parser.add_argument('--build',type=Path,default=root/'work/dev-build/win')
parser.add_argument('--output',type=Path,default=root/'outputs',help='Destination folder, outputs/ by default')
add_dependencies(parser)
args=parser.parse_args()
binary=args.build/'Hwaddoru_artefacts/Release/Hwaddoru.exe'
vial=args.vial_build/'win/Vial.vst3'
encoder=binary.parent/'Encoders/lame.exe'
monginst=binary.parent/'Instruments/PlugIns/Monginst.vst3'
piano=monginst/'Contents/x86_64-win/Monginst.vst3' if monginst.is_dir() else monginst
if encoder.read_bytes() != (root/'app/Assets/Encoders/windows/lame.exe').read_bytes():
    raise ValueError('LAME executable does not match the build inputs')
for executable in (binary, vial, encoder, piano):
    with executable.open('rb') as stream:
        header=stream.read(64)
        stream.seek(struct.unpack_from('<I',header,0x3c)[0])
        pe=stream.read(26)
    if header[:2]!=b'MZ' or pe[:6]!=b'PE\0\0\x64\x86' or pe[24:26]!=b'\x0b\x02':
        raise ValueError(f'Expected a Windows x64 executable at {executable}')
    if bool(struct.unpack_from('<H',pe,22)[0]&0x2000) != (executable in (vial,piano)):
        raise ValueError(f'Unexpected Windows PE file type at {executable}')
with tempfile.TemporaryDirectory(prefix='hwaddoru-win-package-') as staging:
    destination=Path(staging)/('Hwaddoru-'+release+'-Windows-x64')
    destination.mkdir()
    shutil.copyfile(binary,destination/'Hwaddoru.exe')
    # The build directory may also contain private plug-ins and session assets.
    # Copy only the GM bank and its credits, with no recursive directory merge.
    gm=destination/'Instruments/GM'
    gm.mkdir(parents=True)
    for name in ('TimGM6mb.sf2','COPYRIGHT','GPL-2.0.txt'):
        source=binary.parent/'Instruments/GM'/name
        if source.read_bytes() != (root/'app/Assets/GM'/name).read_bytes():
            raise ValueError(f'GM asset does not match the build inputs: {name}')
        shutil.copyfile(source,gm/name)
    (destination/'Instruments/PlugIns').mkdir()
    shutil.copyfile(vial,destination/'Instruments/PlugIns'/vial.name)
    plugin=destination/'Instruments/PlugIns'/monginst.name
    if monginst.is_dir():
        (plugin/'Contents/x86_64-win').mkdir(parents=True)
        shutil.copyfile(piano,plugin/'Contents/x86_64-win'/piano.name)
        metadata=monginst/'Contents/Resources/moduleinfo.json'
        if metadata.is_file():
            (plugin/'Contents/Resources').mkdir()
            shutil.copyfile(metadata,plugin/'Contents/Resources'/metadata.name)
    else:
        shutil.copyfile(monginst,plugin)
    stage_vial_source(args.vial_build, destination)
    (destination/'Encoders').mkdir()
    shutil.copyfile(encoder,destination/'Encoders/lame.exe')
    stage_notices(destination, args.deps, windows=True)
    for name in ('먼저 읽어주세요.txt','PrivatePlugins.cmd','PrivatePlugins.ps1','FAMISYNTH-II.cmd','FAMISYNTH-II.ps1'):
        shutil.copyfile(root/'app/windows'/name,destination/name)
    refuse_vendor_files(destination)
    manifest=write_manifest(destination)
    archive=package_release(destination, args.output.resolve(), manifest, keep_unpacked=False)
print(archive)
print(f'{archive.stat().st_size/1_000_000:.1f} MB; verified x64 PE, ZIP CRCs and SHA-256')
