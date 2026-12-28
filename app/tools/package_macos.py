"""Create the signed macOS release ZIP, or a private copy for this Mac, under outputs."""
from pathlib import Path
import argparse, plistlib, shutil, subprocess, tempfile
from package_assets import package_release, validate_samples
from package_notices import embed_notices, refuse_vendor_files, release, root, stage_notices
from package_source import add_dependencies, stage_vial_source
parser = argparse.ArgumentParser()
parser.add_argument('--private', action='store_true',
                    help='Folder for this Mac only: workspace samples and a local FAMISYNTH-II, no ZIP')
parser.add_argument('--build', type=Path, default=root/'work/dev-build/mac')
add_dependencies(parser)
parser.add_argument('--output', type=Path, default=root/'outputs', help='Destination folder, outputs/ by default')
args = parser.parse_args()
name = 'Hwaddoru-'+release+'-macOS'+('-private' if args.private else '')
built = args.build/'Hwaddoru_artefacts/Release/Hwaddoru.app'
out = args.output.resolve()

def skip(folder,names):
    ignored={name for name in names if name in ('.DS_Store', 'SampleLibraries',
             'SharedSamples.local', 'PrivatePlugins', 'host-debug.txt') or name.startswith('._')}
    # Only the app's own PlugIns folder is rebuilt below. FAMISYNTH-II keeps the
    # modules that generate its sound in a nested folder with the same name.
    if Path(folder).name=='Contents' and Path(folder).parent.suffix in ('.app','.vst3'):
        ignored.add('_CodeSignature')
    if Path(folder)==built/'Contents':
        ignored|={'PlugIns'}&set(names)
    if Path(folder)==built/'Contents/Resources':
        ignored|={'Licenses','LICENSE.txt','ADDITIONAL-TERMS.txt','THIRD_PARTY_NOTICES.txt'}&set(names)
        if not args.private:
            ignored|={'FAMISYNTH-II'}&set(names)
    return ignored

def copy(source,dest):
    shutil.copyfile(source,dest)
    shutil.copymode(source,dest)
    return dest

def check_famisynth(app,checks):
    # Signing rewrites the vendor binaries, so test the packaged copy itself.
    result=subprocess.run([str(app/'Contents/MacOS/Hwaddoru'),'--fami-test',str(checks)],
                          stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=300)
    if result.returncode:
        report=checks/'famisynth-verification.txt'
        failed=[line for line in report.read_text(encoding='utf-8').splitlines() if line.startswith('FAIL')] if report.is_file() else []
        raise SystemExit('FAMISYNTH-II checks failed in the packaged app\n'+'\n'.join(failed))

def verify_archive(archive):
    # Check the Finder-style extraction before a new ZIP can replace an old one.
    with tempfile.TemporaryDirectory(prefix='hwaddoru-verify-') as check:
        subprocess.run(['/usr/bin/ditto','-x','-k',str(archive),check],check=True)
        subprocess.run(['codesign','--verify','--deep','--strict',str(Path(check)/name/'Hwaddoru.app')],check=True)

with tempfile.TemporaryDirectory(prefix='hwaddoru-release-') as tmp:
    folder=Path(tmp)/name
    folder.mkdir()
    app=folder/'Hwaddoru.app'
    shutil.copytree(built, app, symlinks=True, copy_function=copy, ignore=skip)
    plugins=app/'Contents/PlugIns'
    resources=app/'Contents/Resources'
    vial=plugins/'Vial.vst3'
    monginst=plugins/'Monginst.vst3'
    for source,plugin in ((args.vial_build/'mac/Vial.vst3',vial),
                          (built/'Contents/PlugIns/Monginst.vst3',monginst)):
        shutil.copytree(source,plugin,symlinks=True,copy_function=copy,ignore=skip)
        subprocess.run(['/usr/bin/lipo',plugin/'Contents/MacOS'/plugin.stem,'-verify_arch','arm64'],check=True)
    if not args.private:
        info=plistlib.loads((app/'Contents/Info.plist').read_bytes())
        if (info.get('CFBundleIdentifier')!='studio.nemong.hwaddoru' or
                info.get('CFBundleShortVersionString')!=release.split('-')[0]):
            raise ValueError('App identity or version does not match this release')
        if (app/'Contents/Helpers/lame').read_bytes() != (root/'app/Assets/Encoders/macos/lame').read_bytes():
            raise ValueError('LAME executable does not match build inputs')
        permitted={'GM','RecentFilesMenuTemplate.nib','AppIcon.icns','PrivatePlugins-mac.sh','FAMISYNTH-II-mac.sh','Kilohearts-mac.sh'}
        if any(p.name not in permitted for p in resources.iterdir()):
            raise ValueError('Unexpected resource in the compiled app. Use a clean release build.')
        if {p.name for p in (resources/'GM').iterdir()}!={'TimGM6mb.sf2','COPYRIGHT','GPL-2.0.txt'}:
            raise ValueError('Unexpected GM folder contents')
    for asset in ('TimGM6mb.sf2','COPYRIGHT','GPL-2.0.txt'):
        if (resources/'GM'/asset).read_bytes() != (root/'app/Assets/GM'/asset).read_bytes():
            raise ValueError(f'GM asset does not match build inputs: {asset}')
    stage_vial_source(args.vial_build, folder)
    stage_notices(folder, args.deps)
    embed_notices(folder, resources)
    for script in ('PrivatePlugins-mac.sh','FAMISYNTH-II-mac.sh','Kilohearts-mac.sh'):
        copy(root/'app/tools'/script,app/'Contents/Resources'/script)
    if args.private:
        validate_samples()
        (app/'Contents/Resources/SharedSamples.local').write_text('workspace\n', encoding='ascii')
    if not args.private:
        refuse_vendor_files(folder)
        if {p.name for p in (app/'Contents/Helpers').iterdir()}!={'lame','FamiEngine'}:
            raise ValueError('Unexpected helper in application bundle')
    component=app/'Contents/Resources/FAMISYNTH-II/FAMISYNTH-II.component'
    vendor=[*component.rglob('*.sem'),component] if component.is_dir() else []
    for item in [*vendor,*sorted((app/'Contents/Helpers').iterdir()),vial,monginst,app]:
        subprocess.run(['codesign','--force','--sign','-',str(item)],check=True,capture_output=True)
    subprocess.run(['codesign','--verify','--deep','--strict',str(app)],check=True)
    if vendor:
        check_famisynth(app,Path(tmp)/'fami-checks')
    if args.private:
        out.mkdir(parents=True,exist_ok=True)
        target=out/name
        if target.exists():
            raise FileExistsError(f'Existing copy left untouched: {target}')
        shutil.move(folder,target)
        print('Private copy for this Mac',target)
    else:
        shutil.copyfile(root/'app/macos/먼저 읽어주세요.txt',folder/'먼저 읽어주세요.txt')
        refuse_vendor_files(folder)
        archive=package_release(folder, out, keep_unpacked=False,verify_archive=verify_archive)
        print(archive,archive.stat().st_size,'bytes')
