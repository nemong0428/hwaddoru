"""Fetch official FAMISYNTH-II assets for a local personal build."""
import argparse,hashlib,io,urllib.request,zipfile
from pathlib import Path
parser=argparse.ArgumentParser()
parser.add_argument('--archive',type=Path,help='Existing official FAMISYNTH-II archive')
parser.add_argument('--platform',choices=['mac','windows'],default='mac')
args=parser.parse_args()
name,expected={
 'mac':('FAMISYNTH-II_MacAU.zip','c97ebe7775d7c38372301c5c918c8e0ab642f918856c6f192b5f359c37be2341'),
 'windows':('FAMISYNTH-II_Win64bitVST3.zip','33c4190877707a4dc54ae749fe4b5ef61ea95a6adee8e502df507bf4ad888b66')
}[args.platform]
url='https://mu-station.chillout.jp/plugins/FAMISYNTH-II/'+name
data=args.archive.read_bytes() if args.archive else urllib.request.urlopen(url,timeout=30).read()
if hashlib.sha256(data).hexdigest()!=expected:
    raise SystemExit('Vendor archive differs from the verified 3.0.4 archive; review the new version before use.')
base=Path(__file__).resolve().parents[2]/'work/deps/FAMISYNTH-II'/args.platform
with zipfile.ZipFile(io.BytesIO(data)) as archive:
    for name in archive.namelist():
        if name.endswith('/'):continue
        if args.platform=='windows' and '/into VST3 folder/FAMISYNTH-II/' in name:
            relative=name.split('/into VST3 folder/FAMISYNTH-II/',1)[1]
        elif args.platform=='windows' and name.endswith('.vstpreset'):
            relative='Presets/'+Path(name).name
        elif args.platform=='mac' and '/into component folder/' in name:
            relative=name.split('/into component folder/',1)[1]
        elif name.endswith('.aupreset'):relative='Presets/'+Path(name).name
        elif name.endswith('.pdf'):relative='How to install - mu-station.pdf'
        else:continue
        path=base/relative
        if not path.resolve().is_relative_to(base.resolve()):raise SystemExit('Invalid archive path')
        path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(archive.read(name))
print('Official FAMISYNTH-II 3.0.4 assets ready:',base)
