"""Generate offline editions of Hwaddoru's embedded Korean help."""
import base64
import json
from pathlib import Path
import re
import shutil

APP = Path(__file__).resolve().parents[1]
SOURCE = APP / 'Guide'
OUT = APP.parent / 'outputs'
VERSION = re.search(r'set\(HWADDORU_RELEASE "([^"]+)"', (APP/'CMakeLists.txt').read_text(encoding='utf-8'))[1]
CREDIT = ('Piano samples · Salamander Grand Piano V3+20161209, Alexander Holm, retuned by Markus Fiedler. '
          'CC BY 3.0 · https://creativecommons.org/licenses/by/3.0/ · '
          'https://freepats.zenvoid.org/Piano/acoustic-grand-piano.html#SalamanderGrandPiano')
TABS = ['작곡 입문', '사용 가이드', '악기와 믹싱']
PARTS = [('learn',0,'기초 수업'), ('lab',0,'악보 실습'), ('manual',1,'따라 하기'),
         ('reference',1,'기능별 참고서'), ('sound',2,'음색 실습')]

def read(name):
    return json.loads((SOURCE / (name+'.json')).read_text(encoding='utf-8'))

def uri(path, kind):
    return 'data:'+kind+';base64,'+base64.b64encode(path.read_bytes()).decode('ascii')

def catalog():
    figures = read('figures')
    chapters, pictures = [], {}
    for name, tab, group in PARTS:
        number = 0
        for index, row in enumerate(read(name), 1):
            if name=='manual' and row['title'].startswith('용어집') and group!='용어집':
                group,number = '용어집',0
            number += 1
            key = f'{name}-{index}'
            row.update(id=key,tab=tab,group=group,num=f'{number:02d}')
            if row['intro']=='@HWADDORU_VERSION@':
                row['intro']='Hwaddoru '+VERSION
            assert row['title'] and row['intro'] and row['sections'], key
            assert all(s['heading'] and s['body'] for s in row['sections']), key
            if key in figures:
                fig = row['fig'] = figures.pop(key)
                assert 0 <= fig['after'] <= len(row['sections']) and fig['caption']
                pic = fig['file']
                if pic not in pictures:
                    pictures[pic] = uri(APP/'Assets/Guide'/pic, 'image/png')
            chapters.append(row)
    assert not figures, figures
    return chapters,pictures

def practice(lab, output=OUT):
    directory = output / f'Hwaddoru-{VERSION}-Practice'
    directory.mkdir(exist_ok=True)
    downloads = []
    for name, title in [('Practice.hwaddoru','빈 실습'), ('Example.hwaddoru','완성 예시'), ('Mozart-K265.mid','MIDI')]:
        path = SOURCE/'practice'/name
        if name.endswith('.hwaddoru'):
            p = json.loads(path.read_text(encoding='utf-8'))
            assert p['bpm']==lab['bpm'] and p['beatsPerBar']==2 and p['denominator']==4
            # Downloadable projects use the portable built-in GM piano. The
            # app creates its own Hikari Grand track for the interactive lab.
            track = p['tracks'][0]
            assert track['instrument']=='gm' and track['gmProgram']==0 and not track['pluginXml']
            clip = track['clips'][0]
            assert clip['length']==sum(lab['lengths']) and len(p['tracks'])==1
            notes = clip['notes']
            if name.startswith('Example'):
                assert [n['pitch'] for n in notes]==lab['pitches']
                assert [n['length'] for n in notes]==lab['lengths']
                assert all(n['start']==sum(lab['lengths'][:i]) for i,n in enumerate(notes))
            else:
                assert not notes
        else:
            assert path.read_bytes().startswith(b'MThd')
        shutil.copyfile(path, directory/name)
        downloads.append(dict(label=title,filename=name,href=uri(path, 'application/octet-stream')))
    shutil.copyfile(SOURCE/'practice/Mozart-K265.mp3',directory/'Mozart-K265.mp3')
    (directory/'읽어보기.txt').write_text('화또루  ·  작은별 여덟 마디\n\nPractice.hwaddoru를 열고 Cmd/Ctrl+Shift+S로 다른 이름으로 저장하세요. 두 실습 파일은 내장 GM 피아노를 사용합니다. Piano 01을 더블클릭한 뒤 ‘기본’ 도구와 Snap을 켜고 1/4을 고르세요. 한 칸보다 길게 입력되면 격자를 1/8로 바꿨다가 1/4로 돌리세요.\n작업 화면에서 F1 → 작곡 입문 → 실습 바로가기를 눌러 2단계부터 이어서 실습하세요.\nExample.hwaddoru는 비교용입니다. Mozart-K265.mid에는 음표와 박자 정보가 담겨 있습니다.\n\n'+lab['sections'][-1]['body']+'\n'+lab['source']+'\n\nMozart-K265.mp3는 같은 연주를 Salamander Grand Piano로 녹음한 미리듣기입니다. 앱에서 여는 실습은 Monginst의 Hikari Grand를 사용합니다.\n'+CREDIT+'\n',encoding='utf-8')
    return downloads

def plain(chapters, output=OUT, *, update_source=True):
    lines = ['화또루  ·  HWADDORU  '+VERSION,'',
             '메인 창에서 F1을 누르면 도움말 그림을 확대하거나 실습 프로젝트를 열 수 있습니다.',
             '처음 작곡한다면 작곡 입문 1~4장을 읽고 ‘실습 · 작은별 여덟 마디’로 이동해 보세요.',
             '메뉴 이름은 화면에 표시되는 표기를 따릅니다. Cmd/Ctrl은 Mac에서 Command, Windows에서 Ctrl입니다.',
             '', '목차','']
    last = ''
    for c in chapters:
        if last!=c['group']:
            last=c['group']
            lines.extend(['',TABS[c['tab']]+'  ·  '+last])
        lines.append('  '+c['num']+'   '+c['title'])
    for c in chapters:
        lines += ['','━'*36,TABS[c['tab']]+'  ·  '+c['group']+'  '+c['num'],c['title'],'',c['intro']]
        for s in c['sections']:
            lines += ['', '■ '+s['heading'],s['body']]
        if 'source' in c:
            lines += [c['source']]
    result='\n'.join(lines)+'\n'
    if update_source:
        (APP/'USERGUIDE.ko.txt').write_text(result,encoding='utf-8')
    (output/f'화또루_{VERSION}_사용법.txt').write_text(result,encoding='utf-8')

def generate(output=OUT, *, update_source=True):
    output.mkdir(exist_ok=True, parents=True)
    chapters,pictures=catalog()
    lab=next(c for c in chapters if c['id']=='lab-1')
    downloads=practice(lab, output)
    plain(chapters, output, update_source=update_source)
    data=json.dumps(dict(tabs=TABS,chapters=chapters,pictures=pictures,downloads=downloads,credit=CREDIT,preview=uri(SOURCE/'practice/Mozart-K265.mp3','audio/mpeg')),
                    ensure_ascii=False,separators=(',',':')).replace('<',r'\u003c')
    template=(APP/'tools/guide_reader.html').read_text(encoding='utf-8')
    destination=output/f'화또루_{VERSION}_가이드.html'
    destination.write_text(template.replace('@VERSION@',VERSION).replace('@PLANET@',uri(APP/'Assets/hwaddoru-logo.png','image/png')).replace('@BOOK@',data),encoding='utf-8')
    print(VERSION, len(chapters), 'topics,', sum(len(c['sections']) for c in chapters), 'sections,', len(pictures), 'images')
    return destination

if __name__=='__main__':
    generate()
