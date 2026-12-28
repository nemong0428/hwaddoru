"""고정한 커밋의 JUCE와 SANA를 work/deps에 준비한다.

  python3 app/tools/fetch_deps.py             없으면 내려받고, 있으면 검사한다
  python3 app/tools/fetch_deps.py --check     내려받지 않고 검사만 한다
  python3 app/tools/fetch_deps.py --save-sana 로컬 SANA 수정 내용을 패치 파일에 저장한다

이미 있는 폴더는 지우거나 덮어쓰지 않는다. Git과 Python 3.9 이상이 필요하다.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEPS = ROOT / 'work/deps'
SANA_PATCH = ROOT / 'app/ThirdParty/Hwaddoru-SANA-full.patch'
SANA_FILTER = SANA_PATCH.with_name('Hwaddoru-SANA-DspUtils.h')
FILTER_REL = 'Source/DSP/DspUtils.h'
LIBRARIES = {
    'JUCE': dict(url='https://github.com/juce-framework/JUCE.git',
                 commit='454fe891acc8204f99f4ef1e3a28c84b1a4da145', patch=None),
    'SANA_8BIT_VST': dict(url='https://github.com/m-masaki72/SANA_8BIT_VST.git',
                          commit='fb8c1f17ae863e415277939eee47e42320594bcc', patch=SANA_PATCH),
}


def git(folder, *args, index=None):
    env = dict(os.environ)
    # 다른 저장소의 훅이나 셸에서 실행해도 지정한 폴더만 다룬다.
    for name in ('GIT_DIR', 'GIT_WORK_TREE', 'GIT_INDEX_FILE', 'GIT_PREFIX'):
        env.pop(name, None)
    if index:
        env['GIT_INDEX_FILE'] = str(index)
    # 줄 끝을 바꾸면 Windows에서 패치와 비교가 어긋난다.
    run = subprocess.run(['git', '-c', 'core.autocrlf=false', '-c', 'core.safecrlf=false', *args],
                         cwd=folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if run.returncode:
        detail = run.stderr.decode('utf-8', 'replace').strip()
        raise RuntimeError(f'git {args[0]} 실패 ({folder})\n{detail}')
    return run.stdout


def trees(folder, commit, patch):
    """기준 커밋에 패치를 적용한 트리와 현재 작업 트리의 해시. 실제 인덱스는 건드리지 않는다."""
    with tempfile.TemporaryDirectory() as temp:
        wanted, current = Path(temp) / 'wanted', Path(temp) / 'current'
        git(folder, 'read-tree', commit, index=wanted)
        if patch:
            git(folder, 'apply', '--cached', '--whitespace=nowarn', str(patch), index=wanted)
            # 원본 필터 본문은 패치에 담지 않고 JUCE 기반 구현으로 교체한다.
            blob = git(folder, 'hash-object', '-w', str(SANA_FILTER)).decode().strip()
            git(folder, 'update-index', '--cacheinfo', '100644', blob, FILTER_REL, index=wanted)
        git(folder, 'read-tree', commit, index=current)
        git(folder, 'add', '-A', index=current)
        return (git(folder, 'write-tree', index=wanted), git(folder, 'write-tree', index=current))


def check(name, folder, spec):
    if not (folder / '.git').exists():
        # 소스 ZIP에서 푼 폴더에는 Git 정보가 없다.
        print(f'{name}  Git 정보가 없어 버전을 확인하지 못했습니다. 있는 그대로 사용합니다.')
        return
    head = git(folder, 'rev-parse', 'HEAD').decode().strip()
    if head != spec['commit']:
        raise RuntimeError(f'{name} 버전이 다릅니다.\n  기준 {spec["commit"]}\n  현재 {head}\n  위치 {folder}')
    wanted, current = trees(folder, spec['commit'], spec['patch'])
    if wanted != current:
        hint = ('\n수정한 내용을 보존하려면 --save-sana로 패치 파일을 갱신하세요.' if spec['patch'] else '')
        raise RuntimeError(f'{name} 내용이 저장소에 기록된 기준과 다릅니다. {folder}{hint}')
    print(f'{name}  확인 완료 ({head[:10]})')


def fetch(name, folder, spec):
    folder.parent.mkdir(parents=True, exist_ok=True)
    # 끝까지 성공한 폴더만 제 이름으로 옮긴다. 중간에 끊겨도 반쪽짜리가 남지 않는다.
    temp = Path(tempfile.mkdtemp(prefix=f'.{name}-', dir=folder.parent))
    try:
        print(f'{name}  내려받는 중 ({spec["commit"][:10]})', flush=True)
        git(temp, 'init', '-q')
        git(temp, 'config', 'core.autocrlf', 'false')
        git(temp, 'remote', 'add', 'origin', spec['url'])
        git(temp, 'fetch', '-q', '--depth', '1', 'origin', spec['commit'])
        git(temp, 'checkout', '-q', '--detach', spec['commit'])
        if spec['patch']:
            git(temp, 'apply', '--whitespace=nowarn', str(spec['patch']))
            shutil.copyfile(SANA_FILTER, temp / FILTER_REL)
        check(name, temp, spec)
        temp.rename(folder)
    finally:
        if temp.exists():
            shutil.rmtree(temp, ignore_errors=True)


def save_sana():
    spec, folder = LIBRARIES['SANA_8BIT_VST'], DEPS / 'SANA_8BIT_VST'
    if not (folder / '.git').exists():
        raise RuntimeError(f'Git 정보가 있는 SANA 폴더가 필요합니다. {folder}')
    with tempfile.TemporaryDirectory() as temp:
        index = Path(temp) / 'index'
        git(folder, 'read-tree', spec['commit'], index=index)
        git(folder, 'add', '-A', index=index)
        patch = git(folder, 'diff', '--cached', '--binary', '--full-index', '--no-color', '--no-ext-diff',
                    '--no-renames', '--src-prefix=a/', '--dst-prefix=b/', spec['commit'], '--',
                    '.', ':(exclude)' + FILTER_REL, index=index)
    if not patch:
        raise RuntimeError('SANA에 수정된 내용이 없습니다. 패치 파일은 그대로 두었습니다.')
    replacement = (folder / FILTER_REL).read_bytes()
    if not replacement or b'CMyFilter' in replacement:
        raise RuntimeError('JUCE 기반 SANA 필터 교체본이 없습니다. 기존 패치를 유지합니다.')
    SANA_FILTER.write_bytes(replacement)
    SANA_PATCH.write_bytes(patch)
    print(f'SANA 패치 저장  {SANA_PATCH.relative_to(ROOT)}')
    check('SANA_8BIT_VST', folder, spec)


def main():
    parser = argparse.ArgumentParser(description='JUCE와 SANA 소스 준비')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true', help='내려받지 않고 검사만')
    mode.add_argument('--save-sana', action='store_true', help='로컬 SANA 수정 내용을 패치 파일에 저장')
    args = parser.parse_args()
    if not shutil.which('git'):
        raise RuntimeError('Git이 필요합니다.')
    if args.save_sana:
        return save_sana()
    for name, spec in LIBRARIES.items():
        folder = DEPS / name
        if folder.exists():
            check(name, folder, spec)
        elif args.check:
            raise RuntimeError(f'{name} 폴더가 없습니다. {folder}')
        else:
            fetch(name, folder, spec)


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding='utf-8', errors='replace')
    try:
        main()
    except (RuntimeError, OSError) as error:
        sys.exit(f'오류  {error}')
