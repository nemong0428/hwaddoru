"""The licence texts every binary package has to carry, and the files none may carry."""
import shutil
import tempfile
from pathlib import Path
from guide_book import generate as generate_guide
from package_source import release, root, verify_sana

# Libraries inside JUCE that end up in the application, and the file with their terms.
JUCE_PARTS = {
    'zlib': 'juce_core/zip/zlib/LICENSE',
    'HarfBuzz': 'juce_graphics/fonts/harfbuzz/COPYING',
    'SheenBidi': 'juce_graphics/unicode/sheenbidi/LICENSE',
    'LunaSVG': 'juce_graphics/drawables/lunasvg/LICENSE',
    'PlutoVG': 'juce_graphics/drawables/lunasvg/plutovg/LICENSE',
    'FreeType': 'juce_graphics/drawables/lunasvg/plutovg/source/FTL.TXT',
    'libpng': 'juce_graphics/image_formats/pnglib/LICENSE',
    'jpeglib': 'juce_graphics/image_formats/jpglib/README',
    'libwebp': 'juce_graphics/image_formats/libwebp/COPYING',
    'FLAC': 'juce_audio_formats/codecs/flac/Flac Licence.txt',
    'libogg': 'juce_audio_formats/codecs/ogg/COPYING',
    'libvorbis': 'juce_audio_formats/codecs/vorbis/COPYING',
    'Opus': 'juce_audio_formats/codecs/opus/opus/COPYING',
    'opusfile': 'juce_audio_formats/codecs/opus/opusfile/COPYING',
    'libopusenc': 'juce_audio_formats/codecs/opus/libopusenc/COPYING',
    'VST3-SDK': 'juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt',
}


def stage_notices(folder, deps, windows=False):
    verify_sana(deps)

    def copy(source, name):
        target = folder / name
        target.parent.mkdir(parents=True, exist_ok=True)
        if not source.stat().st_size:
            raise ValueError(f'Empty notice {source}')
        shutil.copyfile(source, target)

    copy(root / 'LICENSE', 'LICENSE.txt')
    copy(root / 'ADDITIONAL-TERMS.txt', 'ADDITIONAL-TERMS.txt')
    copy(root / 'app/THIRD_PARTY_NOTICES.txt', 'THIRD_PARTY_NOTICES.txt')
    # Do not update the checkout or race the other platform's guide generator.
    with tempfile.TemporaryDirectory(prefix='hwaddoru-guide-') as tmp:
        copy(generate_guide(Path(tmp), update_source=False), '화또루 가이드.html')
        copy(Path(tmp) / f'화또루_{release}_사용법.txt', '사용법.txt')

    juce = deps / 'JUCE'
    copy(juce / 'LICENSE.md', 'Licenses/JUCE/LICENSE.md')
    copy(juce / 'JUCE.spdx.json', 'Licenses/JUCE/JUCE.spdx.json')
    parts = dict(JUCE_PARTS)
    if windows:
        parts['ASIO-SDK'] = 'juce_audio_devices/native/asio/LICENSE.txt'
    for name, path in parts.items():
        copy(juce / 'modules' / path, f'Licenses/JUCE/{name}.txt')
    copy(deps / 'SANA_8BIT_VST/LICENSE', 'Licenses/SANA-8BIT/LICENSE.txt')
    vendored = root / 'app/ThirdParty'
    for path in sorted(vendored.rglob('*')):
        if path.is_file() and path.name in ('COPYING', 'LICENSE', 'LICENSE.txt', 'UPSTREAM.txt'):
            copy(path, 'Licenses/' + path.relative_to(vendored).as_posix())
    # The BSD terms of this header sit in its opening comment.
    header = (vendored / 'libebur128/ebur128/queue/sys/queue.h').read_text(encoding='utf-8')
    (folder / 'Licenses/libebur128/queue-LICENSE.txt').write_text(header[:header.index('*/') + 3], encoding='utf-8')
    copy(root / 'app/Assets/Encoders/COPYING', 'Licenses/LAME-COPYING.txt')
    if windows:  # lame.exe links this runtime statically.
        copy(root / 'app/Assets/Encoders/MinGW-w64-runtime.txt', 'Licenses/LAME-MinGW-w64-runtime.txt')
    copy(root / 'app/Assets/Fonts/LICENSE.txt', 'Licenses/Galmuri.txt')

    monginst = root / 'app/Monginst'
    for name in ('LICENSE', 'CREDITS.txt'):
        copy(monginst / name, 'Licenses/Monginst/' + name)
    for name in ('AGPL-3.0.txt', 'CC-BY-3.0.txt', 'Galmuri-OFL.txt', 'JUCE.md',
                 'Salamander-NOTICE.txt', 'Salamander-README.txt', 'TinySoundFont-MIT.txt',
                 'VST3-SDK-MIT.txt', 'Versilian-CC0.txt'):
        copy(monginst / 'Licenses' / name, 'Licenses/Monginst/Licenses/' + name)


def embed_notices(folder, resources):
    # A Finder install and an in-app upgrade both move only Hwaddoru.app.
    shutil.copytree(folder / 'Licenses', resources / 'Licenses')
    for name in ('LICENSE.txt', 'ADDITIONAL-TERMS.txt', 'THIRD_PARTY_NOTICES.txt'):
        shutil.copyfile(folder / name, resources / name)


def refuse_vendor_files(folder):
    """FAMISYNTH-II, the effects and Microsoft's runtime come from their makers, never from us."""
    allowed = {'Kilohearts-mac.sh', 'FAMISYNTH-II-mac.sh', 'PrivatePlugins-mac.sh'}
    words = ('famisynth', 'privateplugins', 'vc_redist', 'supermassive', 'ott.vst3', 'kilohearts', '.aupreset', '.vstpreset', '.component', '.sem')
    for path in folder.rglob('*'):
        name = path.relative_to(folder).as_posix().lower()
        if path.is_symlink():
            raise ValueError(f'Symbolic link in a public package: {path}')
        if path.suffix.lower() == '.vst3' and path.name not in ('Vial.vst3', 'Monginst.vst3'):
            raise ValueError(f'Unreviewed instrument in a public package: {path}')
        if name.endswith(('.pkg', '.dmg', '.dll', '.vst', '.aaxplugin', '.vital', '.vitalbank')):
            raise ValueError(f'Unexpected binary or preset in public package: {path}')
        if path.name not in allowed and any(word in name for word in words):
            raise ValueError(f'Third-party file in a public package: {path}')
