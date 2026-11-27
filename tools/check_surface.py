"""Structural and binding checks; the native MPC renderer is not emulated."""
from surface_states import *
from PIL import Image
skin=PROJECT/'skins'
assert len(UI['tabs'])==(6 if GROUP_MODEL else 1)
if GROUP_MODEL:assert [t['tabName'] for t in UI['tabs']]==['HOME','OSC','FILTER','ENV','MOD','FX'],'tab bar'
assert len(VIEWS)==40 and [sum(v['group']==g for v in VIEWS) for g in range(7)]==[4,4,2,6,8,10,6]
assert all(len(v['sections'])<=32 and all(len(s['items'])<=16 for s in v['sections']) for v in VIEWS)
replacement={x['key']:x['value'] for x in UI['replacementStrings']}
assert len(replacement['Parameter '+str(NAMES['Target'])])==429
assert len(replacement['Parameter '+str(NAMES['Parameter'])])==770
assert 'Parameter '+str(NAMES['Value']) not in replacement
assert replacement['Parameter '+str(NAMES['voice override'])]==['Kill','Steal']
assert len(replacement['Parameter '+str(NAMES['Table Step'])])==512
assert len(replacement['Parameter '+str(NAMES['Favourite Step'])])==512
# 0.3.42: the table rows are the data wheel's focus stops, like the LIBRARY rows.
# Each row accepts hardware focus, remaps its Data handle onto Table Step and writes
# its own Select Table Row N on a tap; the separate cursor tile is gone.
TABLE_ROWS=int(re.search(r'kTableRows=(\d+)',(PROJECT/'src/FullSynth.h').read_text(encoding='utf-8')).group(1))
def walk(entries):
    for entry in entries:
        yield entry
        kind=entry['componentData'].get('type')
        if kind in DEFS:yield from walk(DEFS[kind]['componentsData'])
osc=next(i for i,v in enumerate(VIEWS) if v['chart']==0)
table_rows=[e for e in walk(DEFS[f'view-{osc}']['componentsData']) if e['componentData']['type'].startswith('table-row-')]
assert len(table_rows)==TABLE_ROWS,len(table_rows)
for number,entry in enumerate(table_rows):
    assert entry['bounds']['acceptsHWFocus']=='Yes',number
    remap={p['key']:p['value'] for p in entry['handle remapping']['map']}
    assert remap['Data']=='WithName[Table Step]/Parameter '+str(NAMES['Table Step']),(number,remap)
    definition=DEFS[entry['componentData']['type']]
    assert [a['handleName'] for a in definition['actions']]==['Parameter '+str(NAMES['Select Table Row %d'%(number+1)])],(number,definition['actions'])
    assert any(c['componentData']['type']=='Knob' for c in definition['componentsData']),number
assert 'table-cursor' not in DEFS
# 0.3.44: the SAMPLE page's file fader is the same six-row picker, on its own step.
SAMPLE_ROWS=int(re.search(r'kSampleRows=(\d+)',(PROJECT/'src/FullSynth.h').read_text(encoding='utf-8')).group(1))
assert len(replacement['Parameter '+str(NAMES['Sample Step'])])==512
sample_page=next(i for i,v in enumerate(VIEWS) if v['title']=='Sample')
sample_def=DEFS[f'view-{sample_page}']
sample_rows=[e for e in walk(sample_def['componentsData']) if e['componentData']['type'].startswith('sample-row-')]
assert len(sample_rows)==SAMPLE_ROWS,len(sample_rows)
for number,entry in enumerate(sample_rows):
    assert entry['bounds']['acceptsHWFocus']=='Yes',number
    remap={p['key']:p['value'] for p in entry['handle remapping']['map']}
    assert remap['Data']=='WithName[Sample Step]/Parameter '+str(NAMES['Sample Step']),(number,remap)
    definition=DEFS[entry['componentData']['type']]
    assert [a['handleName'] for a in definition['actions']]==['Parameter '+str(NAMES['Select Sample Row %d'%(number+1)])],(number,definition['actions'])
    assert any(c['componentData']['type']=='Knob' for c in definition['componentsData']),number
sample_file='Parameter '+str(NAMES['Sample File'])
assert not any(sample_file in pair['value'] for e in walk(sample_def['componentsData']) for pair in e['handle remapping']['map']),'the sample file fader is gone'
mapping=json.loads((skin/('Q-Links - Force.json' if GROUP_MODEL else 'Q-Links.json')).read_text())['Screen Mode Q-Links']['map']
if GROUP_MODEL:
    # One Q-Link map per tab, each bound to its group slots, so a knob names
    # the group it belongs to instead of a shared page model. The schema needs
    # all sixteen keys; the Force's first 8-knob bank is Q-Links 1..8 under Row.
    assert len(mapping)==6 and all(m['Bank Direction']=='Row' for m in mapping)
    for g,m in enumerate(mapping):
        assert m['Tab']==g+1 and len(m['Q-Links'])==16,(g,len(m['Q-Links']))
        for slot in range(8):assert m['Q-Links'][f'Q-Link {slot+1}']==NAMES[f'Group {g} Slot {slot+1}'],(g,slot)
        for slot in range(8,16):assert m['Q-Links'][f'Q-Link {slot+1}']==-1,(g,slot)
else:
    assert len(mapping)==1 and mapping[0]['Bank Direction']=='RowTopDown'
    for slot in range(16):
        row,col=divmod(slot,4);assert mapping[0]['Q-Links'][f'Q-Link {13+col-row*4}']==NAMES[f'UI Control {slot+1}']
image_cache={}
def image_size(name):
    if name not in image_cache:image_cache[name]=Image.open(skin/name).size
    return image_cache[name]
def parameter(h,mapping):
    h=resolve(h,mapping);m=re.search(r'Parameter (\d+)',h)
    assert m,('Unresolved native handle',h)
    n=int(m[1]);assert 0<=n<len(PARAMS) and n!=NAMES['Full Engine'];return n
checked=0
for page,section,values in states():
    leaves=expand(tab_entries(page),values);checked+=1
    for e in leaves:
        d=e['data'];kind=e['kind'];x,y,r,b=e['box'];w,h=r-x,b-y
        if kind=='Label':assert d['type']!='Text'
        for field,value in d.items():
            if isinstance(value,str) and (field=='handleName' or field.endswith('Handle') or field=='dataHandle'):
                p=parameter(value,e['mapping'])
                if kind=='Envelope':assert 'Parameter '+str(p) not in replacement
        if kind=='Button':
            assert w>=64 and h>=52,(e['name'],w,h)
            for name in ['onImage','offImage']:assert image_size(d[name])==(w,h)
            p=parameter(d['handleName'],e['mapping'])
            if p==NAMES['UI Page']:assert d['numButtonsInGroup']==40 and 0<=d['buttonId']<40
            if p==NAMES['UI Group']:assert d['numButtonsInGroup']==7
            if GROUP_MODEL and any(p==NAMES[f'Group {g} Section'] for g in range(7)):
                assert d['numButtonsInGroup']==8 and 0<=d['buttonId']<7,(e['name'],d['buttonId'],d['numButtonsInGroup'])
        if kind=='Knob':
            # The ValueSlider draws only the value text, so its bounds are a text box
            # of any size; every other knob is a film strip at a native control size.
            if d.get('knobType')=='FilmStrip':
                assert image_size(d['filmStrip'])==(w,h*d['numFrames'])
                assert (w,h) in [(112,112),(280,56),(56,112),(120,52),(150,52),(300,56),(120,120),(372,64),(56,56),(64,64),(84,84),(72,72)],(e['name'],w,h)
    if VIEWS[page]['group']==1 and isinstance(VIEWS[page]['chart'],int) and section==0:
        segments=[e for e in leaves if e['name'].startswith('wave column')]
        left=min(e['box'][0] for e in segments);right=max(e['box'][2] for e in segments)
        top=min(e['box'][1] for e in segments);bottom=max(e['box'][3] for e in segments)
        assert (right-left)*9==(bottom-top)*16 and right-left==384,'Oscillator graph must be exactly 16:9'
    if page==24 and section==0:
        assert len([e for e in leaves if e['name']=='Effect switch'])==9,'FX overview must expose all nine effects'
if GROUP_MODEL:
    # One source per page: a regular Force page must switch on its own group's
    # 8-step section handle alone (its strip writes that one), the MATRIX and the
    # pickers on UI Section alone. Two handles for one section jumped back and forth.
    for page,section,values in states():
        only=dict(values);strip=f"Group {VIEWS[page]['group']} Section"
        if VIEWS[page]['chart'] in ('mxtable','pickgroup','picktarget'):only[NAMES[strip]]=PARAMS[NAMES[strip]]['default']/7
        else:only[NAMES['UI Section']]=PARAMS[NAMES['UI Section']]['default']/31
        leaves=expand(tab_entries(page),only)
        assert any(e['kind']=='Label' and 64<=e['box'][1]<568 for e in leaves),(page,section,'section must follow exactly one handle')
result=audit();assert not result['errors'],result['errors']
print(f'PASS: 40 module views / {checked} states, seven footer groups, all nine FX, exact 16:9 oscillator graphs, native-size controls, table and sample rows on the data wheel focus, complete bindings, Q-Link map, no control under the Q-Link sidebar and no label/control collisions')
