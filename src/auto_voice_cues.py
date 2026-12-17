'''Explicit staged voice timing. Program audio is never a cutaway conditioning input.'''
from hashlib import sha256
import json

from project_dialogue_cast import _ordinary, _pairs, _uuid
from prepared_generation import pinned_bytes

FRAME = 1000  # 24 kHz / 24 fps
MAX_FRAMES = 121
REVIEWED = ('back', 'over_shoulder', 'offscreen', 'insert')
HIDDEN = REVIEWED + ('reaction',)
COVERAGE = HIDDEN + ('visible', 'uncertain')
VISIBLE_ANGLES = {
    'front': 'front-facing',
    'three_quarter_left': 'three-quarter view from the left',
    'three_quarter_right': 'three-quarter view from the right',
}


def validate(doc, speakers):
    if (type(doc) is not dict or set(doc) != {'version','turns'} or type(doc['version']) is not int
            or doc['version'] != 1 or type(doc['turns']) is not list or len(doc['turns']) != len(speakers)):
        raise ValueError('Stage the complete voice timeline for this script again.')
    fields = {'turn_index','speaker_id','start_ms'}
    for n,(turn,speaker) in enumerate(zip(doc['turns'],speakers),1):
        if (type(turn) is not dict or set(turn) not in (fields,fields|{'coverage'})
                or type(turn['turn_index']) is not int or turn['turn_index'] != n
                or _uuid(turn['speaker_id']) != _uuid(speaker['id'])
                or turn.get('coverage','visible') not in COVERAGE):
            raise ValueError(f'Line {n}: the voice cue must match this actor and camera view.')
        ms = turn['start_ms']
        if ms is not None and (type(ms) is not int or not 0 <= ms < 121000):
            raise ValueError(f'Line {n}: choose an automatic start or an absolute time in milliseconds.')
    return doc['turns']


def schedule(staged, samples, padding):
    '''Fit whole-frame cuts around exact PCM windows without stretching or trimming.

    Work backward first: a later explicit start can limit earlier automatic
    pauses. Keep ordinary shot lengths where possible. One spoken line per
    shot; don't silently slip an overlapping or impossible boundary.
    '''
    turns = validate(staged['voice_cues'], staged['speakers'])
    lengths = [len(pcm)//2 for pcm in samples]
    starts = [None if t['start_ms'] is None else t['start_ms']*24 for t in turns]
    bounds = [(0,len(turns)*MAX_FRAMES)]
    for i in reversed(range(len(turns))):
        first, count = starts[i], lengths[i]
        lo, hi = bounds[-1]
        if first is None:
            span = (count + FRAME - 1)//FRAME
            hi -= span
        else:
            lo = max(lo, (first + count + FRAME - 1)//FRAME)
            if lo > hi:
                raise ValueError(f'Line {i+1}: voice overlaps the next shot. Choose a later next start or Auto.')
            hi = first//FRAME
        lo = max(0,lo - MAX_FRAMES)
        if lo > hi or i == 0 and lo > 0:
            raise ValueError(f'Line {i+1}: the voice timing cannot fit the shot. Use Auto or split the line.')
        bounds.append((lo,hi))
    result = []
    cut = 0
    for i,(turn,count,pad) in enumerate(zip(turns,lengths,padding)):
        lo, hi = bounds[-i-2]
        n = (count + FRAME - 1)//FRAME
        first = starts[i]
        if first is None:
            first = (cut + min(7,pad//3,hi-cut-n))*FRAME
        stop = (first+count+FRAME-1)//FRAME
        end = min(max(cut+n+pad, lo, stop), hi, cut+MAX_FRAMES)
        if first < cut*FRAME or stop > end or not cut < end <= cut+MAX_FRAMES:
            raise ValueError(f'Line {i+1}: choose an earlier or automatic cue. No words were trimmed.')
        cue = dict(start_sample=first, sample_count=count, sample_rate=24000,
                   coverage=turn.get('coverage','visible'))
        result.append((end-cut, first-cut*FRAME, stop-first//FRAME, cue))
        cut = end
    return result


def mode(row):
    return row.get('cue',{}).get('coverage','visible')


def hidden(row):
    return mode(row) in HIDDEN


def subject(coverage, speaker, cast):
    if coverage in ('offscreen','insert'):
        return None
    if coverage == 'reaction':
        listeners = [uid for uid in cast if uid != speaker]
        if len(listeners) != 1:
            raise ValueError('Choose a single listening actor for this shot.')
        return listeners[0]
    return speaker


def bind_frames(job, staged, frozen, index_sha):
    '''Bind selected camera views; never invent a rear shot from a front portrait.'''
    from auto_staged_draft import SHA, LIMIT
    turns = validate(staged['voice_cues'],staged['speakers'])
    cast = {_uuid(a['id']):a for a in frozen}
    required = {t['turn_index'] for t in turns if t.get('coverage') in REVIEWED}
    chosen = {}
    if required and index_sha is None:
        raise ValueError(f'Line {min(required)}: select a reviewed 512 x 288 starting frame for this camera view.')
    if index_sha is not None:
        if not isinstance(index_sha,str) or not SHA.fullmatch(index_sha):
            raise ValueError('Reopen the approved set of starting frames.')
        folder = job.parent.parent/'production-drafts'/staged['staged_draft']['draft_id']/'coverage'
        _ordinary(folder,directory=True)
        index = folder/'index.json'
        _ordinary(index)
        raw = pinned_bytes(index,index_sha,LIMIT)
        data = json.loads(raw.decode('utf-8-sig'),object_pairs_hook=_pairs)
        if (type(data) is not dict or set(data) != {'version','staged_draft','shots'}
                or type(data['version']) is not int or data['version'] != 1
                or data['staged_draft'] != staged['staged_draft']
                or type(data['shots']) is not list or not 1 <= len(data['shots']) <= len(turns)):
            raise ValueError('Review the exact starting frames for this staged draft.')
        sheets = {uid:a['reference_sha256'] for uid,a in cast.items()}
        from auto_scene_frames import _read_png, MAX_PNG
        last = 0
        for shot in data['shots']:
            n = shot.get('turn_index') if type(shot) is dict else None
            if type(n) is not int or not last < n <= len(turns):
                raise ValueError('Approved frames must match unique script lines in order.')
            last = n
            turn = turns[n-1]
            coverage = turn.get('coverage','visible')
            if coverage not in REVIEWED and coverage != 'visible':
                raise ValueError(f'Line {n}: this camera view does not use a custom frame.')
            expected = dict(turn_index=n, speaker_id=_uuid(turn['speaker_id']),
                            coverage=coverage, reviewed=True, cast=sheets)
            if coverage == 'visible':
                orientation = shot.get('orientation')
                if type(orientation) is not str or orientation not in VISIBLE_ANGLES:
                    raise ValueError(f'Line {n}: confirm a front or three-quarter view of this speaker, with only their mouth visible.')
                expected['orientation'] = orientation
            if (shot.get('reviewed') is not True
                    or {k:v for k,v in shot.items() if k not in ('frame_sha256','action')} != expected
                    or type(shot.get('frame_sha256')) is not str or not SHA.fullmatch(shot['frame_sha256'])):
                raise ValueError(f'Line {n}: confirm the exact shot, Cast and camera view.')
            action = shot.get('action','')
            if (type(action) is not str or len(action)>200 or any(ord(c)<32 for c in action)
                    or staged['lines'][n-1].strip().casefold() in action.casefold()):
                raise ValueError(f'Line {n}: describe only the silent action, without the dialogue.')
            name = f'shot-{n:02}.png'
            _ordinary(folder/name)
            blob = pinned_bytes(folder/name,shot['frame_sha256'],MAX_PNG)
            _read_png(blob,(512,288))
            dest = job/('frame-'+name)
            with dest.open('xb') as out:
                out.write(blob)
            chosen[n] = dict(file=dest.name, sha256=shot['frame_sha256'], action=action,
                             coverage_sha256=index_sha)
            if coverage == 'visible':
                chosen[n].update(orientation=orientation,who='the exact selected speaker in the approved frame')
        if missing:=required - chosen.keys():
            raise ValueError(f'Line {min(missing)}: the approved set is missing this camera view.')
    portraits = {uid:a['cast_portrait'] for uid,a in cast.items()}
    for turn in turns:
        n = turn['turn_index']
        uid = _uuid(turn['speaker_id'])
        coverage = turn.get('coverage','visible')
        who = subject(coverage,uid,cast)
        source = chosen[n] if n in chosen else portraits[who]
        cast[uid]['portraits'][str(n-1)] = dict(source,coverage=coverage,picture_actor_id=who)


def prompt(row, style, source):
    motion = {
        'back': 'Only the rear of the foreground actor is seen. Keep their face hidden. Gentle breathing and a slight shoulder shift.',
        'over_shoulder': 'Stay behind the foreground actor throughout. Keep their face hidden. Small natural shifts in their shoulders. The listener beyond them reacts silently with a blink or change of gaze.',
        'reaction': 'One silent listener. A small change of expression, a blink or a breath, lips at rest.',
        'offscreen': 'Hold on the scene away from the unseen actor. Natural environmental movement. No people enter the frame.',
        'insert': 'Stay on this detail. Subtle movement within the shot. No people enter the frame.',
    }[mode(row)]
    return (f"{style['name']}. {style['art_direction']} Maintain the exact framing and cast in this reference. "
            f"{motion} {source.get('action','')} No talking mouths, new faces, text, cuts or camera zoom.")


def verify_guide(directory,row):
    if 'cue' in row:
        path = directory/'guide.wav'
        _ordinary(path)
        if sha256(path.read_bytes()).hexdigest() != row['program_sha256']:
            raise ValueError('The exact timed voice recording has changed.')


def verify_selection(doc, metadata, rows):
    '''Retake/Produce use the same staged cue policy as the original render.'''
    if 'voice_cues' not in metadata and 'voice_cues' not in doc and not any('cue' in r for r in rows):
        return
    if doc.get('voice_cues') != metadata.get('voice_cues'):
        raise ValueError('Voice timing no longer matches the staged script.')
    turns = validate(metadata.get('voice_cues'),doc['speakers'])
    cast = {_uuid(a['id']) for a in metadata['cast']}
    for row,turn in zip(rows,turns,strict=True):
        cue = row.get('cue')
        coverage = turn.get('coverage','visible')
        if (type(cue) is not dict or cue.get('coverage') != coverage or cue.get('sample_rate') != 24000
                or type(cue.get('start_sample')) is not int or type(cue.get('sample_count')) is not int
                or cue['sample_count'] <= 0 or row.get('picture_actor_id') != subject(coverage,row['actor_id'],cast)
                or (turn['start_ms'] is not None and cue['start_sample'] != turn['start_ms']*24)
                or row.get('picture_only',False) is not (coverage in HIDDEN)):
            raise ValueError('The approved picture, voice or intended camera view changed.')
        start = cue['start_sample'] - row['start_frame']*FRAME
        if (start//FRAME != row['lead_frames']
                or (start+cue['sample_count']+FRAME-1)//FRAME != row['lead_frames']+row['speech_frames']):
            raise ValueError('The recorded speech is outside its original shot.')

def render_signature(root,directory,row):
    from auto_retake import file_hash
    verify_guide(directory,row)
    silent = hidden(row)
    graph = 'prepared_picture.dgl' if silent else 'prepared_dialogue.dgl'
    return dict(graph_sha256=file_hash(root/'src'/graph), cue=row['cue'],
                speech_conditioned=not silent, recipe_sha256=file_hash(directory/'job.json'),
                actor_id=row['actor_id'], picture_actor_id=row['picture_actor_id'],
                reference_sha256=file_hash(directory/'ref.png'), program_sha256=row['program_sha256'],
                latent_sha256=None if silent else file_hash(directory/'guide.npy'))


def verify_render(root,directory,row,receipt):
    from auto_retake import file_hash
    expected = render_signature(root,directory,row)
    if (expected['reference_sha256'] != row['picture_sha256']
            or receipt != dict(expected,raw_sha256=file_hash(directory/'raw.avi'))):
        raise ValueError('The picture was not generated from this exact shot and voice selection.')


def assess(directory,row,ff,speaking):
    # First-frame intent does not prove generated anatomy, motion, or lip sync.
    # No automatic listener/speaker region inference. Never score another face.
    coverage = mode(row)
    if coverage == 'visible':
        return dict(speaking(directory,row,ff,picture='solo-speaking'),
                    lip_sync='required',lip_sync_verified=False)
    if coverage == 'uncertain':
        return dict(status='unassessed',reason='speaker_visibility_uncertain',
                    lip_sync='review',lip_sync_verified=False)
    visibility = 'back' if coverage == 'over_shoulder' else coverage
    try:
        from actor_motion import inspect_take
        result = inspect_take(directory,row,ff,visibility=visibility)
    except (ImportError, OSError):
        result = dict(status='not_applicable' if coverage in ('offscreen','insert') else 'unassessed',
                      reason='visual_review_no_actor_region')
    return dict(result,lip_sync='not_applicable',lip_sync_verified=False,coverage=coverage)
