"""Separate Auto Produce shot previews, take selection, and explicit final export."""
import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import secrets
import shutil
import stat
import subprocess
import tempfile
import traceback
import wave

import auto_produce as auto
import auto_voice_cues as timing

INDEX = 'oddtake-auto-retake-index'
CANDIDATE = 'oddtake-auto-retake-candidate'
SELECTION = 'oddtake-auto-retake-selection'
GUID = re.compile(r'[a-fA-F0-9]{8}(?:-[a-fA-F0-9]{4}){3}-[a-fA-F0-9]{12}')
SHOT = re.compile(r'shot-(?:0[1-9]|[1-9][0-9])')
SHA = re.compile(r'[a-f0-9]{64}')
MAX_JSON = 1024 * 1024
MAX_MEDIA = 1024**3
FPS = 24
TAKE_LEAVES = {'raw': 'raw.avi', 'reference': 'ref.png', 'guide': 'guide.wav',
               'latent': 'guide.npy', 'recipe': 'job.json'}
ROOT_FILES = ('deps/vulkan/sd-cli.exe', 'assets/ltx-test/transformer.gguf',
              'assets/ltx-test/encoder.gguf', 'assets/ltx-test/video-vae.safetensors',
              'assets/ltx-test/audio-vae.safetensors')


def plain(path, *, folder=False):
    """Reject symlinks/junctions for the project-local object being opened."""
    st = path.lstat()
    if getattr(st, 'st_file_attributes', 0) & 0x400 or stat.S_ISLNK(st.st_mode):
        raise ValueError('Retakes cannot follow links or junctions.')
    if not (stat.S_ISDIR(st.st_mode) if folder else stat.S_ISREG(st.st_mode)):
        raise ValueError('Retake input is not the expected file or folder.')
    return st


def ident(value):
    if not isinstance(value, str) or not GUID.fullmatch(value):
        raise ValueError('Choose an exact Auto Produce job in this project.')
    return value.casefold()


def same_id(value, path):
    return ident(value) == ident(path.name)


def sha_ok(value):
    if not isinstance(value, str) or not SHA.fullmatch(value):
        raise ValueError('Retake source fingerprint is missing or invalid.')
    return value


def file_hash(path):
    if not 0 < plain(path).st_size <= MAX_MEDIA:
        raise ValueError('Retake source is empty or outside its size limit.')
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def read_doc(path, expected=None):
    if not 0 < plain(path).st_size <= MAX_JSON:
        raise ValueError('Retake receipt is empty or exceeds its size limit.')
    with path.open('rb') as stream:
        data = stream.read(MAX_JSON+1)
    if len(data) > MAX_JSON:
        raise ValueError('Retake receipt exceeds its size limit.')
    digest = hashlib.sha256(data).hexdigest()
    if expected is not None and digest != sha_ok(expected):
        raise ValueError('The selected retake receipt changed. Open it again.')
    def unique(pairs):
        doc={}
        for key,value in pairs:
            if key in doc:raise ValueError('Duplicate key in retake receipt.')
            doc[key]=value
        return doc
    doc=json.loads(data.decode('utf-8-sig'),object_pairs_hook=unique)
    if not isinstance(doc,dict):
        raise ValueError('Retake receipt must be an object.')
    return doc,digest


def scoped(project, value, leaf=None):
    """Only existing ordinary files below this project's automatic-production."""
    if not isinstance(value,str):
        raise ValueError('Retake source needs a project-relative path.')
    rel=PurePosixPath(value)
    if (rel.as_posix()!=value or rel.is_absolute() or len(rel.parts)<3
            or rel.parts[0]!='automatic-production' or '..' in rel.parts
            or any(':' in part or '\\' in part for part in rel.parts)
            or (leaf is not None and rel.name!=leaf)):
        raise ValueError('Retake source is outside the expected project path.')
    ident(rel.parts[1])
    path=project
    for part in rel.parts[:-1]:
        path=path/part
        plain(path,folder=True)
    file=path/rel.name
    plain(file)
    return file


def pin(project,path):
    rel=path.relative_to(project).as_posix()
    return {'path':rel,'sha256':file_hash(scoped(project,rel,path.name))}


def pinned(project,record,leaf):
    if not isinstance(record,dict) or set(record)!={'path','sha256'}:
        raise ValueError('Retake source is missing its exact path and fingerprint.')
    path=scoped(project,record['path'],leaf)
    if file_hash(path)!=sha_ok(record['sha256']):
        raise ValueError(f'The saved {leaf} changed. Retake was not applied.')
    return path


def project_scope(raw):
    if not isinstance(raw,str):
        raise ValueError('Choose the named project used to make the cut.')
    p=Path(raw)
    if not p.is_absolute() or str(p).startswith(('\\\\','//')) or '..' in p.parts:
        raise ValueError('Retakes require an ordinary local project folder.')
    ident(p.name)
    for ancestor in (*reversed(p.parents),p):
        plain(ancestor,folder=True)
    p=p.resolve(strict=True)
    plain(p/'automatic-production',folder=True)
    return p


def job_scope(project, raw, *, existing=True):
    if not isinstance(raw,(str,Path)):
        raise ValueError('Choose a project-owned Auto Produce job.')
    d=Path(raw)
    ident(d.name)
    if not d.is_absolute() or '..' in d.parts or d.parent.resolve(strict=True)!=project/'automatic-production':
        raise ValueError('Retakes must stay in the selected project.')
    plain(d.parent,folder=True)
    d=project/'automatic-production'/d.name
    if existing:
        plain(d,folder=True)
    return d


def renderer_signature():
    # Digest the small workflow code, and pin the size/time of the exact native
    # program and large checkpoints without reading tens of GB on each retake.
    paths={}
    for rel in ROOT_FILES:
        st=plain(auto.ROOT/rel)
        paths[rel]=[st.st_size,st.st_mtime_ns]
    return {'graph_sha256':file_hash(auto.ROOT/'src/prepared_dialogue.dgl'),'files':paths}


def recipe(path,row,expected):
    if plain(path).st_size > MAX_JSON:
        raise ValueError('The saved shot recipe is too large.')
    with path.open('rb') as stream:
        raw=stream.read(MAX_JSON+1)
    if len(raw)>MAX_JSON or hashlib.sha256(raw).hexdigest()!=sha_ok(expected):
        raise ValueError('The saved shot recipe changed before it could be read.')
    data=json.loads(raw.decode('utf-8-sig'))
    if (not isinstance(data,list) or not 1<=len(data)<=40
            or not all(isinstance(item,str) for item in data)):
        raise ValueError('The saved shot recipe is not a supported LTX recipe.')
    if data.count('--dgl-input')!=1:
        raise ValueError('The saved shot prompt is missing.')
    i=data.index('--dgl-input')
    if i+1>=len(data) or not data[i+1].startswith('shot_prompt='):
        raise ValueError('The saved shot prompt is missing.')
    prompt=data[i+1][len('shot_prompt='):]
    if not (1<=len(prompt)<=4000) or '\0' in prompt:
        raise ValueError('The saved shot prompt cannot be reused.')
    fields={}
    for i,key in enumerate(data):
        if key!='--dgl-arg':continue
        if i+1>=len(data) or '=' not in data[i+1]:
            raise ValueError('The saved shot settings are incomplete.')
        k,v=data[i+1].split('=',1)
        if k in fields:raise ValueError('The saved shot settings are ambiguous.')
        fields[k]=v
    seed=fields.get('seed','')
    if (fields.get('width')!='512' or fields.get('height')!='288'
            or fields.get('frames')!=str(row['frame_count']) or not re.fullmatch(r'\d{1,10}',seed)
            or int(seed)>2147483647):
        raise ValueError('The exact original shot size, frames or seed is missing.')
    if 'cue' in row:
        silent=timing.hidden(row)
        graph='src/prepared_picture.dgl' if silent else 'src/prepared_dialogue.dgl'
        if (data[:5]!=['deps/vulkan/sd-cli.exe','-M','dgl','--script',graph]
                or ('encoded_path' in fields)==silent):
            raise ValueError('The shot recipe does not match the selected voice conditioning.')
    # Never execute the saved command or its paths: only extract these data.
    return prompt,int(seed)


def leaves(picture_only):
    return {k:name for k,name in TAKE_LEAVES.items() if not (picture_only and k=='latent')}


def take(project,directory,*,picture_only=False):
    files={k:pin(project,directory/name) for k,name in leaves(picture_only).items()}
    if picture_only:
        files.update(picture_only=True,picture_graph_sha256=file_hash(auto.ROOT/'src/prepared_picture.dgl'))
    files['raw_path']=files['raw']['path']
    return files


def review_notes(directory,*,checked_evidence=None):
    if checked_evidence is None:
        report=directory/'speech-motion.json'
        try:
            evidence,_=read_doc(report)
        except (OSError,ValueError,TypeError,RecursionError):
            # Advisory analysis is not the picture/audio playback receipt.
            return 'Speech motion was not checked. Review the shot before using it.',''
    else:
        evidence=checked_evidence  # in-process result after strict decode and dry-guide check
    verdict=evidence.get('status')
    quality=motion_note(verdict if isinstance(verdict,str) and verdict in auto.MOTION_RESULTS else 'unassessed')
    return cue_warning(quality,evidence),diagnostic_note(evidence)


def warning(directory):
    return review_notes(directory)[0]


def diagnostic_note(evidence):
    notes=evidence.get('diagnostics')
    if not isinstance(notes,list):
        return ''
    # These are operational notes, not an assessment of picture quality.
    if 'contact_sheet_unavailable' in notes:
        return 'The review contact sheet is unavailable. The shot preview is available.'
    if 'visual_metrics_unavailable' in notes or 'motion_report_unavailable' in notes:
        return 'Some diagnostic details could not be saved. The shot preview is available.'
    return ''


def cue_warning(quality,evidence):
    if evidence.get('status')=='unassessed':
        if evidence.get('lip_sync')=='not_applicable':
            return 'The speaking mouth is out of view. Check the picture movement, not the lips.'
        if evidence.get('lip_sync')=='review':
            return 'The speaker uses the Cast portrait. Check whether their mouth is visible before judging sync.'
    if evidence.get('lip_sync')=='not_applicable' and evidence.get('status') in ('camera_only','static_picture'):
        return 'The shot may look still. Check the movement before keeping it.'
    return quality


def motion_note(verdict):
    if verdict in ('camera_only','static_picture'):
        return 'Automatic review did not see independent picture motion during speech. Watch the take and decide.'
    if verdict=='motion_qc_failed':
        return 'Automatic checks flagged the picture motion or contrast. Watch the take and decide.'
    if verdict=='unassessed':
        return 'Speech motion could not be checked. Review this shot manually.'
    return ''


def check_rows(index, *, previews=False):
    rows=index.get('shots')
    if not isinstance(rows,list) or not 1<=len(rows)<=99:
        raise ValueError('The completed cut has no saved shot selection.')
    start=0
    names=('number','start_frame','keep_frames','frame_count','lead_frames','speech_frames')
    for num,row in enumerate(rows,1):
        if not isinstance(row,dict) or any(type(row.get(k)) is not int for k in names):
            raise ValueError('A retake shot is missing its exact frame timing.')
        keep,frames,lead,speech=(row[k] for k in names[2:])
        if (row.get('shot_id')!=f'shot-{num:02}' or row['number']!=num or row['start_frame']!=start
                or not 1<=keep<=frames<=121 or lead<0 or speech<1 or lead+speech>keep
                or not isinstance(row.get('actor'),str) or not 1<=len(row['actor'])<=120
                or not isinstance(row.get('warning'),str)):
            raise ValueError('The saved shot selection or timing is invalid.')
        if not isinstance(row.get('raw'),dict) or row.get('raw_path')!=row['raw'].get('path'):
            raise ValueError('The selected footage is missing its source binding.')
        if previews:
            preview_record(row)
            if type(row.get('needs_retake')) is not bool or type(row.get('quality_confirmed',False)) is not bool:
                raise ValueError('The selected preview is missing its saved review status.')
            if type(row.get('line_number')) is not int or row['line_number']!=num:
                raise ValueError('The selected shot is not bound to its exact script line.')
            sha_ok(row.get('line_sha256'))
        start+=keep
    if index.get('frames')!=start or index.get('fps')!=FPS:
        raise ValueError('The cut no longer has the recorded frame count or frame rate.')
    return rows


def preview_record(row):
    path=row.get('preview_path')
    if not isinstance(path,str) or PurePosixPath(path).name not in {'preview.mp4','candidate.mp4'}:
        raise ValueError('A selected shot is missing its playable preview.')
    return {'path':path,'sha256':sha_ok(row.get('preview_sha256'))}


def pinned_preview(project,row):
    item=preview_record(row)
    return pinned(project,item,PurePosixPath(item['path']).name)


def script_data(path,expected):
    script,_=read_doc(path,expected)
    lines=script.get('lines')
    if not isinstance(lines,list) or not lines or not all(isinstance(line,str) and line for line in lines):
        raise ValueError('The prepared review has no exact script lines.')
    return script


def line_digest(line):
    return hashlib.sha256(line.encode('utf-8')).hexdigest()


def locked_story(project,index):
    # The generated script, timed guide sources and shared mix are one review
    # package. No automatic revoice or rewriting is implied by editing a line.
    try:
        script=pinned(project,index['script'],'script.json')
    except (OSError,ValueError,TypeError,KeyError) as err:
        raise ValueError('The preview script changed. Prepare fresh scene previews before continuing.') from err
    doc=script_data(script,index['script']['sha256'])
    if index.get('script_warning','')!=script_warning(doc):
        raise ValueError('The story review warning no longer matches the locked script.')
    if index.get('direction_warning','')!=direction_warning(doc):
        raise ValueError('The scene planning note no longer matches the locked script.')
    lines=doc['lines']
    rows=index['shots']
    if any(key in doc or key in index for key in ('staged_draft','speakers','source_dialogue')):
        from auto_staged_draft import pins,snapshot
        source=pins(doc.get('staged_draft'))
        metadata,_=snapshot(project,source)
        if index.get('staged_draft')!=source:
            raise ValueError('The selected review no longer matches its staged script.')
        raw=index.get('source_dialogue')
        if not isinstance(raw,dict) or raw.get('sha256')!=source['script_sha256']:
            raise ValueError('The exact reviewed source script is missing.')
        # Scope and preserve the original staging bytes separately from the
        # review JSON (which also includes the per-shot display words).
        pinned(project,raw,'source-dialogue.txt')
        speakers=doc.get('speakers')
        if (not isinstance(speakers,list) or len(speakers)!=len(rows)
                or any(not isinstance(voice,dict) or set(voice)!={'id','name'}
                       or ident(voice['id'])!=row.get('actor_id') or voice['name']!=row.get('actor')
                       for row,voice in zip(rows,speakers))):
            raise ValueError('The reviewed shots no longer match their staged speakers.')
        timing.verify_selection(doc,metadata,rows)
    if (len(lines)!=len(rows) or any(row.get('line_number',n)!=n
            or row.get('line_sha256',line_digest(line))!=line_digest(line)
            for n,(row,line) in enumerate(zip(rows,lines),1))):
        raise ValueError('The review no longer matches its saved script lines. Prepare fresh previews.')
    audio=pinned(project,index['audio'],'mix.wav')
    same_wave_duration(audio,index['frames'],2)
    srt=pinned(project,index['subtitles'],'film.srt')
    return script,audio,srt


def script_warning(doc):
    value=doc.get('script_warning','')
    if not isinstance(value,str) or len(value)>300 or any(ord(c)<32 or ord(c)==127 for c in value):
        raise ValueError('The story review warning is unreadable.')
    return value


def direction_warning(doc):
    value=doc.get('direction_warning','')
    if not isinstance(value,str) or len(value)>320 or any(ord(c)<32 or ord(c)==127 for c in value):
        raise ValueError('The scene planning note is unreadable.')
    return value


def preview_top(job,frames=0):
    project=job.parent.parent
    ident(job.name)
    ident(project.name)
    top={'schema':INDEX,'version':1,'job_id':job.name,'project_id':project.name,
         'frames':frames,'fps':FPS,'script':pin(project,job/'script.json')}
    doc=script_data(job/'script.json',top['script']['sha256'])
    if len(doc['lines'])>24:
        raise ValueError('The preview script exceeds the supported number of spoken lines.')
    if 'staged_draft' in doc:
        top.update(staged_draft=doc['staged_draft'],source_dialogue=pin(project,job/'source-dialogue.txt'))
    if message:=script_warning(doc):
        top['script_warning']=message
    if message:=direction_warning(doc):
        top['direction_warning']=message
    return project,top,doc


def publish_partial(job,top,lines,shots,warning,*,terminal):
    msg=' '.join(str(warning).split())[:250] if warning else ''
    index={**top,'partial':True,'expected_shots':len(lines),'preview_warning':msg,'shots':shots}
    auto.save(job/'retake-index.json',index)
    if terminal:
        if shots:
            shown=f"{len(shots)} of {len(lines)} shots are playable. Produce is unavailable."
        else:
            shown='The script is available; no finished shot is available. Produce is unavailable.'
        auto.update(job,'review_partial',f'{shown} {msg}'.strip())
    return False


def record_script_preview(job,terminal_warning=None):
    """Expose the exact text even before audio/render; never invent media."""
    project,top,doc=preview_top(job)
    return publish_partial(job,top,doc['lines'],[],terminal_warning,
                           terminal=terminal_warning is not None)


def pack_review_shot(project,job,r,n,line,start,frames,mix,scratch):
    d=job/r['dir']
    if r.get('text',line)!=line:
        raise ValueError('A voice guide no longer matches its saved script line.')
    quality,diagnostic=review_notes(d,checked_evidence=r.get('_motion_evidence'))
    entry={'shot_id':f'shot-{n:02}','number':n,'actor':r['actor'],'start_frame':start,
           'line_number':n,'line_sha256':line_digest(line),
           'keep_frames':r['keep'],'frame_count':r['frames'],'lead_frames':r['lead'],
           'speech_frames':r['speech'],'needs_retake':bool(r.get('needs_retake')),
           'warning':r.get('retake_warning') or quality,'diagnostic_note':diagnostic,**take(project,d,picture_only=timing.hidden(r))}
    if 'actor_id' in r:
        entry['actor_id']=ident(r['actor_id'])
    if 'cue' in r:
        if entry['guide']['sha256']!=r['program_sha256'] or entry['reference']['sha256']!=r['picture_sha256']:
            raise ValueError('The program guide or reviewed frame changed before packaging.')
        entry.update(cue=r['cue'],picture_actor_id=r['picture_actor_id'])
    recipe(d/'job.json',entry,entry['recipe']['sha256'])
    picture=scratch/f'picture-{n}.avi'
    pcm=scratch/f'picture-{n}.wav'
    try:
        snapshot(project,entry['raw'],'raw.avi',picture)
        slice_audio(mix,pcm,start,r['keep'],frames)
        auto.update(job,'working',f"Preparing shot preview {n}.")
        preview=d/'preview.mp4'
        video_output(preview,[(picture,r['keep'])],pcm,r['keep'],size=(512,288))
        preview_pin=pin(project,preview)
        entry.update(preview_path=preview_pin['path'],preview_sha256=preview_pin['sha256'])
        return entry
    finally:
        picture.unlink(missing_ok=True)
        pcm.unlink(missing_ok=True)


def record_review(job,rows,*,available=None,terminal_warning=None):
    """Seal only verified independent previews; former exports remain untouched."""
    frames=sum(r['keep'] for r in rows)
    project,top,doc=preview_top(job,frames)
    top.update(audio=pin(project,job/'mix.wav'),subtitles=pin(project,job/'film.srt'),
               renderer=renderer_signature())
    same_wave_duration(job/'mix.wav',frames,2)
    lines=doc['lines']
    if len(lines)!=len(rows):
        raise ValueError('The number of saved lines does not match the prepared shots.')
    selected={r['index']:r for r in (rows if available is None else available)}
    start=0
    chosen=[]
    errors=[]
    if terminal_warning:
        errors.append(str(terminal_warning))
    require_workspace(job)
    with tempfile.TemporaryDirectory(prefix='shot-preview-inputs-',dir=job) as folder:
        scratch=Path(folder)
        mix=snapshot(project,top['audio'],'mix.wav',scratch/'mix.wav')
        for n,r in enumerate(rows,1):
            shot=selected.get(n-1)
            if shot is not None:
                try:
                    if any(shot[k]!=r[k] for k in ('keep','frames','lead','speech','actor')):
                        raise ValueError('The original shot timing or speaker changed.')
                    chosen.append(pack_review_shot(project,job,shot,n,lines[n-1],start,frames,mix,scratch))
                except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as error:
                    errors.append(f'Shot {n}: {error}')
            start+=r['keep']
    if errors or len(chosen)!=len(rows):
        warning_text=' '.join(errors) or 'Some shots did not finish.'
        (job/'preview-failures.log').write_text(warning_text,encoding='utf-8')
        return publish_partial(job,top,lines,chosen,warning_text,terminal=True)
    index={**top,'shots':chosen}
    try:
        check_rows(index,previews=True)
        locked_story(project,index)
    except (OSError,ValueError,RuntimeError) as error:
        return publish_partial(job,top,lines,chosen,error,terminal=True)
    auto.save(job/'retake-index.json',index)
    noted=[str(row['number']) for row in chosen if row['needs_retake'] or row['warning']]
    message='Scene previews are ready. Review the shots, then choose Produce.'
    if top.get('script_warning'):
        message='Scene previews are ready. The script needs review; edit and stage it before Produce.'
    if noted:message+=' Motion notes on shots '+', '.join(noted)+'. Keep them or choose a retake.'
    auto.update(job,'review_ready',message)
    return True


def read_base(project,job,expected=None):
    index_path=job/'retake-index.json'
    if not index_path.is_file():
        raise ValueError('This older cut has no saved take selection. Prepare new scene previews.')
    index,digest=read_doc(index_path,expected)
    state,_=read_doc(job/'progress.json')
    if (index.get('schema')!=INDEX or index.get('version')!=1 or 'partial' in index
            or not same_id(index.get('job_id'),job) or not same_id(index.get('project_id'),project)
            or state.get('status') not in {'review_ready','complete'}):
        raise ValueError('Select a review-ready Auto Produce cut with saved takes.')
    legacy=state['status']=='complete'
    rows=check_rows(index,previews=not legacy)
    if legacy:
        receipt,_=read_doc(job/'receipt.json')
        film=pinned(project,index.get('film'),'film.mp4')
        if (film!=job/'film.mp4' or receipt.get('sha256')!=index['film']['sha256']
                or receipt.get('frames')!=index['frames'] or receipt.get('fps')!=FPS):
            raise ValueError('The prior film no longer matches its saved take selection.')
    elif (job/'film.mp4').exists() or 'film' in index:
        raise ValueError('A review folder cannot contain a final film.')
    return index,digest,rows


def require_current_base(project,job,candidate=None):
    # Call only while holding Auto Produce execution locks. Published export
    # siblings have no retake index and never displace the current review.
    latest=None
    superseded=False
    for sibling in (project/'automatic-production').iterdir():
        if not GUID.fullmatch(sibling.name):
            continue
        try:
            plain(sibling,folder=True)
            index_path=sibling/'retake-index.json'
            stamp=plain(index_path).st_mtime_ns
            state,_=read_doc(sibling/'progress.json')
            if state.get('status') not in {'review_ready','complete'}:
                continue
            index,_=read_doc(index_path)
            if (index.get('schema')!=INDEX or index.get('version')!=1
                    or not same_id(index.get('job_id'),sibling)
                    or not same_id(index.get('project_id'),project)):
                continue
            selection=sibling/'selection-receipt.json'
            if selection.is_file():
                approval,_=read_doc(selection)
            elif state['status']=='complete':
                legacy,_=read_doc(sibling/'receipt.json')
                approval=legacy.get('approved_retake')
            else:
                approval=None
        except (OSError,ValueError,TypeError):
            continue
        when=(stamp,sibling.name.casefold())
        if latest is None or when>latest[0]:
            latest=(when,sibling)
        if isinstance(approval,dict) and str(approval.get('base_job_id')).casefold()==job.name.casefold():
            if candidate is not None and str(approval.get('candidate_id')).casefold()==candidate.name.casefold():
                raise ValueError('That retake was already selected. Open the updated scene previews.')
            superseded=True
    if superseded or latest is None or latest[1]!=job:
        raise ValueError('This selection was superseded. Open the current scene previews first.')


def shot(rows,shot_id):
    if not isinstance(shot_id,str) or not SHOT.fullmatch(shot_id):
        raise ValueError('Select one numbered shot.')
    selected=next((x for x in rows if x['shot_id']==shot_id),None)
    if selected is None:raise ValueError('That shot is not in this cut.')
    return selected


def take_files(project,row):
    silent=row.get('picture_only',False)
    if type(silent) is not bool or silent and ('latent' in row or not sha_ok(row.get('picture_graph_sha256'))):
        raise ValueError('Invalid picture-only render receipt.')
    result={k:pinned(project,row.get(k),name) for k,name in leaves(silent).items()}
    if len({file.parent for file in result.values()})!=1:
        raise ValueError('A shot must bind the reference, guide and footage from one take.')
    return result


def same_wave_duration(path,frames,channels):
    with wave.open(str(path)) as w:
        if ((w.getframerate(),w.getsampwidth(),w.getnchannels())!=(24000,2,channels)
                or w.getnframes()!=frames*1000):
            raise ValueError('Saved audio no longer matches the original timing.')
        w.setpos(w.getnframes()-1)
        if len(w.readframes(1))!=2*channels:
            raise ValueError('Saved audio was truncated.')


def require_workspace(out,extra=0):
    if shutil.disk_usage(out).free < 50*1024**3+350_000_000+extra:
        raise ValueError('Free disk space for the retake while keeping 50 GiB free.')


def video_output(out,sources,audio,frames,*,size,copy_audio=False):
    """Repackage saved video and audio; no video or voice inference."""
    import imageio_ffmpeg
    ff=imageio_ffmpeg.get_ffmpeg_exe()
    pending=out
    args=[ff,'-nostdin','-v','error','-xerror','-n']
    graph=[]
    for i,(path,count) in enumerate(sources):
        args+=['-threads','1','-i',str(path)]
        graph.append(f'[{i}:v]trim=end_frame={count},setpts=N/24/TB[v{i}]')
    i=len(sources)
    concat=''.join(f'[v{x}]' for x in range(i))+f'concat=n={i}:v=1:a=0' if i!=1 else '[v0]null'
    graph.append(concat+f',scale={size[0]}:{size[1]}:flags=lanczos:out_color_matrix=bt709,setsar=1,format=yuv420p[out]')
    sound=['-c:a','copy'] if copy_audio else ['-c:a','aac','-ar','48000','-b:a','192k']
    auto.command(args+['-i',str(audio),'-filter_complex_threads','1','-filter_complex',';'.join(graph),
        '-map','[out]','-map',f'{i}:a:0','-r','24','-c:v','libx264','-threads','2','-preset','veryfast','-crf','16',
        '-colorspace','bt709','-color_primaries','bt709','-color_trc','bt709',*sound,
        '-movflags','+faststart','-map_metadata','-1',str(pending)],
        out.parent/'export.log',480)
    check=subprocess.check_output([ff,'-nostdin','-v','error','-xerror','-progress','pipe:1','-threads','2',
        '-i',str(pending),'-map','0:v:0','-map','0:a:0','-f','null','-'],text=True,timeout=240)
    count=re.findall(r'^frame=(\d+)$',check,re.M)
    if not count or int(count[-1])!=frames or not check.strip().endswith('progress=end'):
        raise ValueError('Retake output did not decode at the exact saved frame count.')


def snapshot(project,record,leaf,dst):
    # Hash the bytes actually copied. FFmpeg never opens an original raw
    # source or approved film path after this verified private snapshot.
    src=scoped(project,record['path'],leaf)
    expected=sha_ok(record['sha256'])
    digest=hashlib.sha256()
    size=0
    with src.open('rb') as source, dst.open('xb') as output:
        while chunk:=source.read(1024*1024):
            size+=len(chunk)
            if size>MAX_MEDIA:
                raise ValueError('A retake source exceeds the snapshot size limit.')
            digest.update(chunk)
            output.write(chunk)
    if not size or digest.hexdigest()!=expected:
        raise ValueError(f'The saved {leaf} changed while preparing the exact assembly.')
    return dst


def audio_payload_hash(path):
    import imageio_ffmpeg
    ff=imageio_ffmpeg.get_ffmpeg_exe()
    data=subprocess.check_output([ff,'-nostdin','-v','error','-xerror','-i',str(path),
        '-map','0:a:0','-c:a','copy','-f','hash','-hash','sha256','pipe:1'],text=True,timeout=60)
    match=re.fullmatch(r'SHA256=([a-f0-9]{64})',data.strip())
    if not match:
        raise ValueError('The prior audio stream could not be verified and preserved.')
    return match[1]


def slice_audio(source,output,start,keep,frames):
    same_wave_duration(source,frames,2)
    if start<0 or keep<1 or start+keep>frames:
        raise ValueError('Shot preview extends outside the saved mix.')
    with wave.open(str(source)) as w:
        w.setpos(start*1000)
        data=w.readframes(keep*1000)
    if len(data)!=keep*4000:
        raise ValueError('The saved mix is missing the selected shot audio.')
    with wave.open(str(output),'wb') as w:
        w.setparams((2,2,24000,0,'NONE','not compressed'))
        w.writeframes(data)


def generate(project,job,out,request):
    index,digest,rows=read_base(project,job,sha_ok(request.get('index_sha256')))
    require_current_base(project,job)
    selected=shot(rows,request['shot_id'])
    check_rows(index,previews=True)
    locked_story(project,index)
    pinned_preview(project,selected)
    auto.update(out,'working',f"Retaking shot {selected['number']} ({selected['actor']}).")
    files=take_files(project,selected)
    prompt,old_seed=recipe(files['recipe'],selected,selected['recipe']['sha256'])
    if renderer_signature()!=index.get('renderer'):
        raise ValueError('The original local render setup changed. This cut cannot be retaken safely.')
    require_workspace(out)
    d=out/'take'
    d.mkdir()
    for key in (('reference','guide') if timing.hidden(selected) else ('reference','guide','latent')):
        dst=d/TAKE_LEAVES[key]
        shutil.copyfile(files[key],dst)
        if file_hash(dst)!=selected[key]['sha256']:
            raise ValueError('A saved shot input changed while copying it.')
    same_wave_duration(d/'guide.wav',selected['frame_count'],1)
    row=dict(dir='take',frames=selected['frame_count'],keep=selected['keep_frames'],
             lead=selected['lead_frames'],speech=selected['speech_frames'])
    if 'cue' in selected:
        row.update(cue=selected['cue'],picture_actor_id=selected['picture_actor_id'],
                   actor_id=selected['actor_id'],program_sha256=selected['guide']['sha256'],
                   picture_sha256=selected['reference']['sha256'])
        if timing.hidden(row) and file_hash(auto.ROOT/'src/prepared_picture.dgl')!=selected['picture_graph_sha256']:
            raise ValueError('The original picture-only generator changed; prepare fresh previews.')
    seed=(old_seed+1+secrets.randbelow(2147483647))%2147483648
    # Exactly one manual picture attempt. Never call shoot(), writer(), record(), or guides().
    receipt=auto.run_conditioned_take(out,row,prompt,seed)
    sealed=take(project,d,picture_only=timing.hidden(row))
    opts={'actual_picture':receipt} if 'cue' in row else {}
    evidence=auto.check_clip(out,row,review_first=True,**opts)
    qa_status=evidence.get('status')
    if qa_status not in auto.MOTION_RESULTS or qa_status=='not_applicable' and not timing.hidden(row):
        raise ValueError('The retake did not return a valid speech-motion review.')
    preview=out/'pending-preview.mp4'
    with tempfile.TemporaryDirectory(prefix='preview-inputs-',dir=out) as folder:
        scratch=Path(folder)
        picture=snapshot(project,sealed['raw'],'raw.avi',scratch/'picture.avi')
        mix=snapshot(project,index['audio'],'mix.wav',scratch/'locked-mix.wav')
        audio=scratch/'preview-audio.wav'
        slice_audio(mix,audio,selected['start_frame'],selected['keep_frames'],index['frames'])
        video_output(preview,[(picture,selected['keep_frames'])],audio,
                     selected['keep_frames'],size=(512,288))
    # The playable preview and the later approved source must bind the same bytes.
    take_files(project,sealed)
    read_base(project,job,digest)
    locked_story(project,index)
    require_current_base(project,job)
    if renderer_signature()!=index['renderer']:
        raise ValueError('The local render setup changed during the retake. No candidate was approved.')
    published=out/'candidate.mp4'
    preview.rename(published)
    candidate={'schema':CANDIDATE,'version':1,'project_id':project.name,'base_job_id':job.name,
               'base_index_sha256':digest,'candidate_id':out.name,'shot_id':selected['shot_id'],
               'preview_sha256':file_hash(published),'can_approve':True,
               'warning':cue_warning(motion_note(qa_status),evidence),'diagnostic_note':diagnostic_note(evidence),
               'seed':seed,'status':'unapproved','speech_motion':evidence,'take':sealed}
    auto.save(out/'candidate.json',candidate)
    auto.update(out,'review','Retake ready to preview. The current cut has not changed.')


def approve(project,job,out,request):
    index,digest,rows=read_base(project,job,sha_ok(request.get('index_sha256')))
    selected=shot(rows,request['shot_id'])
    candidate_dir=job_scope(project,request.get('candidate_dir'))
    expected_candidate=sha_ok(request.get('candidate_sha256'))
    require_current_base(project,job,candidate_dir)
    receipt_path=candidate_dir/'candidate.json'
    if not receipt_path.is_file():
        raise ValueError('Preview a finished retake candidate before using it.')
    candidate,candidate_digest=read_doc(receipt_path,expected_candidate)
    state,_=read_doc(candidate_dir/'progress.json')
    if (candidate.get('schema')!=CANDIDATE or candidate.get('version')!=1
            or not same_id(candidate.get('project_id'),project)
            or not same_id(candidate.get('base_job_id'),job)
            or not same_id(candidate.get('candidate_id'),candidate_dir)
            or candidate.get('base_index_sha256')!=digest or candidate.get('shot_id')!=selected['shot_id']
            or candidate.get('status')!='unapproved' or state.get('status')!='review'):
        raise ValueError('The reviewed candidate does not match this shot and original cut.')
    motion=candidate.get('speech_motion')
    status=motion.get('status') if isinstance(motion,dict) else None
    if (type(candidate.get('can_approve')) is not bool or not isinstance(status,str)
            or status not in auto.MOTION_RESULTS
            or not candidate['can_approve'] and status not in auto.MOTION_REVIEW):
        raise ValueError('This candidate is not a verified playable take.')
    if (candidate['take'].get('picture_only',False) is not timing.hidden(selected)
            or candidate['take'].get('picture_graph_sha256')!=selected.get('picture_graph_sha256')
            or status=='not_applicable' and not timing.hidden(selected)):
        raise ValueError('The retake changed the original voice conditioning.')
    quality_note=status in auto.MOTION_REVIEW
    if quality_note and request.get('accept_quality') is not True:
        raise ValueError('Preview this take and choose Use new take to accept its motion note.')
    if file_hash(candidate_dir/'candidate.mp4')!=sha_ok(candidate.get('preview_sha256')):
        raise ValueError('The preview file changed; review was not applied.')
    files=take_files(project,candidate['take'])
    if any(p.parent!=candidate_dir/'take' for p in files.values()):
        raise ValueError('The candidate source belongs to a different attempt.')
    for key in (('reference','guide') if timing.hidden(selected) else ('reference','guide','latent')):
        if candidate['take'][key]['sha256']!=selected[key]['sha256']:
            raise ValueError('The retake changed a frozen portrait or audio guide.')
    original=take_files(project,selected)
    prompt,seed=recipe(files['recipe'],selected,candidate['take']['recipe']['sha256'])
    old_prompt,old_seed=recipe(original['recipe'],selected,selected['recipe']['sha256'])
    if prompt!=old_prompt or seed==old_seed or seed!=candidate.get('seed'):
        raise ValueError('The candidate changed settings other than the shot seed.')
    # Selecting a take is an edit receipt only. Never invoke FFmpeg, mix,
    # export or mutate the previous selection from this action.
    replacement={**selected,**candidate['take'],'needs_retake':quality_note,'quality_confirmed':quality_note,
                 'warning':cue_warning(motion_note(status),motion) if quality_note else candidate.get('warning',''),
                 'diagnostic_note':diagnostic_note(motion),
                 'preview_path':(candidate_dir/'candidate.mp4').relative_to(project).as_posix(),
                 'preview_sha256':candidate['preview_sha256']}
    revised=[replacement if r['shot_id']==selected['shot_id'] else r for r in rows]
    edited={**index,'job_id':out.name,'shots':revised,'base_job_id':job.name,'base_index_sha256':digest}
    # Legacy indexed films remain playable; only selections with real per-shot
    # previews may enter the editable workflow.
    if 'film' in edited:
        edited['legacy_audio_film']=edited.pop('film')
    check_rows(edited,previews=True)
    locked_story(project,index)
    for row in revised:
        pinned(project,row['raw'],'raw.avi')
        pinned_preview(project,row)
    read_doc(receipt_path,candidate_digest)
    auto.save(out/'selection-receipt.json',{'schema':SELECTION,'version':1,
        'base_job_id':job.name,'base_index_sha256':digest,'shot_id':selected['shot_id'],
        'candidate_id':candidate_dir.name,'candidate_sha256':candidate_digest,
        'quality_confirmed':quality_note,'final_published':False})
    auto.save(out/'retake-index.json',edited)
    auto.update(out,'review_ready','New take selected. Preview the shots or choose Produce; no film was exported.')


def export(project,job,out,request):
    index,digest,rows=read_base(project,job,sha_ok(request.get('index_sha256')))
    require_current_base(project,job)
    check_rows(index,previews=True)
    script,audio,srt=locked_story(project,index)
    if index.get('script_warning'):
        raise ValueError('This script has not passed automatic review. Edit and stage it before Produce.')
    noted=[row['shot_id'] for row in rows
           if (row['needs_retake'] or row['warning']) and not row.get('quality_confirmed',False)]
    if request.get('quality_review_shots',[])!=noted:
        raise ValueError('Review the shots with motion notes and confirm keeping them before Produce.')
    for row in rows:
        pinned(project,row['guide'],'guide.wav')
        pinned_preview(project,row)
    sizes=sum(plain(scoped(project,row['raw']['path'],'raw.avi')).st_size for row in rows)
    old_sound=index.get('legacy_audio_film') or index.get('film')
    sizes+=plain(scoped(project,old_sound['path'],'film.mp4')).st_size if old_sound else plain(audio).st_size
    require_workspace(out,sizes)
    auto.update(out,'working','Producing the selected shots with the locked soundtrack.')
    pending=out/'pending.mp4'
    sound_hash=None
    with tempfile.TemporaryDirectory(prefix='export-inputs-',dir=out) as folder:
        d=Path(folder)
        sources=[(snapshot(project,row['raw'],'raw.avi',d/f'{row["shot_id"]}.avi'),row['keep_frames'])
                 for row in rows]
        if old_sound:
            sound=snapshot(project,old_sound,'film.mp4',d/'base-audio.mp4')
            sound_hash=audio_payload_hash(sound)
        else:
            sound=snapshot(project,index['audio'],'mix.wav',d/'locked-mix.wav')
            same_wave_duration(sound,index['frames'],2)
        video_output(pending,sources,sound,index['frames'],size=(1280,720),copy_audio=bool(old_sound))
        if sound_hash and audio_payload_hash(pending)!=sound_hash:
            raise ValueError('Could not retain the approved soundtrack bytes; no film was published.')
    # Refuse stale exports if any selected source, script or guide was changed.
    read_base(project,job,digest)
    require_current_base(project,job)
    locked_story(project,index)
    for row in rows:
        pinned(project,row['raw'],'raw.avi')
        pinned(project,row['guide'],'guide.wav')
        pinned_preview(project,row)
    shutil.copyfile(srt,out/'film.srt')
    shutil.copyfile(script,out/'script.json')
    for key,name in [('subtitles','film.srt'),('script','script.json')]:
        if file_hash(out/name)!=index[key]['sha256']:
            raise ValueError('An exported cut input changed while copying.')
    movie=out/'film.mp4'
    pending.rename(movie)
    published=pin(project,movie)
    receipt=dict(frames=index['frames'],fps=FPS,seconds=index['frames']/FPS,
        source=[512,288],delivery=[1280,720],sha256=published['sha256'],review_job_id=job.name,
        review_index_sha256=digest,source_audio_sha256=index['audio']['sha256'],
        source_script_sha256=index['script']['sha256'],source_shot_sha256=[r['raw']['sha256'] for r in rows],
        copied_audio_payload_sha256=sound_hash,
        quality_accepted_shots=[row['shot_id'] for row in rows
                                if row['shot_id'] in noted or row.get('quality_confirmed',False)])
    if 'staged_draft' in index:
        receipt['staged_draft']=index['staged_draft']
    auto.save(out/'receipt.json',receipt)
    # No retake-index here: export does not become or replace the editable selection.
    auto.update(out,'complete','Final film ready. Your scene previews and prior films are unchanged.')


def run(request,out):
    if request.get('action') not in {'generate','approve','export'}:
        raise ValueError('Choose Retake, Use new take, or Produce.')
    project=project_scope(request.get('project_dir'))
    job=job_scope(project,request.get('job_dir'))
    out=job_scope(project,out,existing=False)
    out.mkdir(exist_ok=False)
    try:
        # Keep serial native video/encoding activity and use the established memory/device guard.
        with ExitStack() as locks:
            for folder in (auto.STUDIO,auto.ROOT):locks.enter_context(auto.execution_lock(folder))
            if request['action']!='approve':
                auto.provider_idle()
            action={'generate':generate,'approve':approve,'export':export}[request['action']]
            action(project,job,out,request)
        return 0
    except Exception as error:
        (out/'error.log').write_text(traceback.format_exc(),encoding='utf8')
        auto.update(out,'failed',str(error)[:250] or 'Retake failed. The original cut is unchanged.')
        return 1


def main(args):
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('request',type=Path)
    p.add_argument('output',type=Path)
    options=p.parse_args(args)
    request,_=read_doc(options.request)
    return run(request,options.output)
