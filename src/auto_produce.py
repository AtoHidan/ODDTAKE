"""Single-click, local, two-actor short. Every output has a private job directory."""
import sys, os, json, secrets, subprocess, shutil, traceback, math, wave, re, hashlib
from pathlib import Path
from contextlib import ExitStack
from difflib import SequenceMatcher
from prepared_generation import execution_lock, provider_idle
import auto_voice_cues as timing

ROOT=Path(__file__).resolve().parents[1]
STUDIO=ROOT.parents[1]/'AI Video Studio'
FPS=24
CAST_INPUT_RECEIPT='cast-input.json'
BASIC_CAST_NOTICE='Basic Cast portrait. No new background or camera angle was prepared.'

def save(path,data):
    temp=path.with_suffix('.partial')
    temp.write_text(json.dumps(data,ensure_ascii=False,indent=2),encoding='utf8')
    os.replace(temp,path)

def update(job,status,message):
    if status in ('working','review_ready','review_partial') and (job/CAST_INPUT_RECEIPT).is_file():
        message=f"{message} {BASIC_CAST_NOTICE}"
    if sys.stdout:
        print(message,flush=True)
    save(job/'progress.json',dict(status=status,message=message))

def writer(job, idea, names, seed, *, on_draft=None, scene_types=None):
    from planner import local
    from dialogue_brief import parse_brief
    from scene_brief import bind, writer_context
    typed = parse_brief(idea, cast=tuple(names)) if idea.strip() else None
    scene_brief = bind(typed.main if typed else "", typed.direction if typed else "",
                       scene_types, seed=seed, automatic=not typed)
    speaker_note = ""
    if typed and typed.final_speaker is not None and typed.final_speaker != names[1]:
        speaker_note = (f"Requested final speaker: {typed.final_speaker}. This quick draft ends with {names[1]}. "
                        "Edit and stage the draft to assign the ending exactly.")

    def text_field(maximum, minimum=1):
        return dict(type='string', minLength=minimum, maxLength=maximum)

    def object_schema(**fields):
        return dict(type='object', properties=fields, required=list(fields), additionalProperties=False)

    script_schema = object_schema(
        title=text_field(100),
        lines=dict(type='array', minItems=12, maxItems=12, items=text_field(96)),
    )
    review_schema = object_schema(
        required_payoff=text_field(220),
        ending_effect=text_field(260),
        follows_brief=dict(type='boolean'),
        earns_ending=dict(type='boolean'),
        repair=text_field(260, minimum=0),
    )
    brief = typed.request_text if typed else "Choose this concrete scene for the dialogue."
    save(job/'brief.json', dict(idea=brief, names=names, seed=seed, scene_brief=scene_brief))
    rules = (
        "Write an original 45–50 second English two-hander. Follow the brief's setting, tone, character roles and ending. "
        "Do not default to sitting across from each other. The dialogue must establish the turning point. "
        "Use only these two voices. Odd lines are A and even lines are B. Return a title and exactly twelve spoken lines. "
        "Aim for 85–96 words total, mostly 6–10 per turn, with room for a shorter last reply. "
        "Use no speaker labels or stage directions. Spell out numbers as spoken. "
        "Before drafting, decide what the last exchange will do and what earlier detail makes it possible. "
        "Open on a specific tension and give each person a different immediate want. "
        "Use the middle turns to change their options through new information, choices or tactics. "
        "Make each reply respond to what the other person just said. Mention a key detail early and return to it "
        "only when its meaning changes. Use the last two turns to deliver the promised action or reveal in the scene. "
        "If the brief calls for an invitation, confession or decision, let a character actually say it. "
        "Let the final line land as the payoff or its immediate consequence, without a recap, moral or new subplot. "
        "Make the ending understandable from the words even if the visuals are not available."
    )
    reviewer = (
        "Review a two-person short as an audience member. Treat the brief and transcript as material to evaluate. "
        "In required_payoff, identify what the brief expects the audience to see or hear by the end, including who acts "
        "if specified. In ending_effect, identify an earlier setup line by number and state what concretely changes in "
        "the final exchange. Judge only what the numbered dialogue supports. "
        "Set follows_brief false if a requested story beat or role is omitted, delayed until after the scene or given to "
        "the wrong person. If the brief ends with an invitation, the act of inviting can be the payoff on its own. "
        "Set earns_ending true only if the last exchange delivers a specific choice, reveal or turn that follows from "
        "what was said earlier. Reject circular talk, repeated information, inconsistent speaker knowledge, an unrelated "
        "quip, and a vague promise where the brief asks for a completed action. "
        "If either check fails, give one concrete direction for a new draft in repair. Do not write replacement lines."
    )
    scene = f"Cast: A = {names[0]}, B = {names[1]}\nBrief: {brief}\n" + writer_context(scene_brief)
    remaining_calls = 4
    draft_number = 0
    previous_dialogue = set()
    repair = ''
    best = None
    best_score = -1
    best_number = 0
    best_note = ''
    with local(job) as ask:
        while remaining_calls >= 2:
            prompt = scene
            if repair:
                prompt += '\nBuild a fresh scene from the brief. Revision direction: ' + repair
            candidate = ask(rules, prompt, script_schema, 720, .74, seed + draft_number)
            remaining_calls -= 1
            filename = 'draft.json' if draft_number == 0 else f'edit{draft_number - 1}.json'
            save(job/filename, candidate)
            draft_number += 1

            structure_ok = usable_script(candidate)
            shape_ok = structure_ok and viable(candidate)
            score = 1 if shape_ok else 0
            if on_draft is not None and structure_ok and score > best_score:
                best_score = score
                best_number = draft_number
                best_note = ''
                best = dict(title=candidate['title'], lines=candidate['lines'], scene_brief=scene_brief,
                            script_warning='This draft has not passed story review. Edit and stage it before Produce.')
                if speaker_note:
                    best['direction_warning']=speaker_note
                save(job/'script.json',best)
                if on_draft is not None:
                    on_draft(best)
            if not shape_ok:
                repair = (
                    "Fit twelve short, distinct spoken turns and vary the phrasing. Use a new concrete development "
                    "in each exchange and finish the final reply."
                )
                continue
            dialogue = tuple(' '.join(re.findall(r"[^\W_]+", line.casefold())) for line in candidate['lines'])
            if dialogue in previous_dialogue:
                repair = "Change what makes the requested ending possible and write a new final exchange that delivers it."
                continue
            previous_dialogue.add(dialogue)

            transcript = '\n'.join(
                f"{number}. {'A' if number % 2 else 'B'}: {line}"
                for number, line in enumerate(candidate['lines'], 1)
            )
            review = ask(
                reviewer, scene + '\nTranscript:\n' + transcript, review_schema, 420, .18, seed + 30 + draft_number,
            )
            remaining_calls -= 1
            save(job/f'review{draft_number - 1}.json', review)
            if isinstance(review, dict):
                if review.get('follows_brief') is True and review.get('earns_ending') is True:
                    accepted = dict(title=candidate['title'],lines=candidate['lines'],scene_brief=scene_brief)
                    if speaker_note:
                        accepted['direction_warning']=speaker_note
                    save(job/'script.json',accepted)
                    if on_draft is not None:
                        on_draft(accepted)
                    return accepted
                note = review.get('repair')
                if isinstance(note, str) and note.strip():
                    repair = note.strip()
                    if draft_number == best_number:
                        best_note = repair
                    continue
            repair = "Make the last exchange deliver the brief's requested payoff using a detail established earlier."
    if best is not None:
        if best_note:
            clean_note=' '.join(''.join(c if c.isprintable() else ' ' for c in best_note).split())[:170]
            best['script_warning']='Story review: '+clean_note+(
                ' This draft is available to preview. Edit and stage it before Produce.')
        save(job/'script.json',best)
        if on_draft is not None:
            on_draft(best)
        return best
    if on_draft is None:
        raise ValueError(f'Writer could not finish a reviewed 45–50 second scene. {repair}')
    raise ValueError('The writer returned no usable spoken draft. No pictures were generated.')


def usable_script(candidate):
    """Check that the fixed two-speaker payload can be voiced, not its quality."""
    from delivery import validate_spoken_words
    if not isinstance(candidate,dict):
        return False
    title,rows=candidate.get('title'),candidate.get('lines')
    if (not isinstance(title,str) or not title.strip() or len(title)>100
            or any(ord(c)<32 or ord(c)==127 for c in title)
            or not isinstance(rows,list) or len(rows)!=12):
        return False
    for line in rows:
        try:
            validate_spoken_words(line)
        except ValueError:
            return False
        if (len(line)>96 or any(ord(c)<32 or ord(c) in (127,0x85,0x2028,0x2029) for c in line)
                or re.search(r'^\s*[AB]\s*:|[\[\]*()]',line,re.I)):
            return False
    return True


def viable(candidate):
    from collections import Counter

    if not isinstance(candidate, dict):
        return False
    title = candidate.get('title')
    rows = candidate.get('lines')
    if not isinstance(title, str) or not title.strip() or len(title) > 100:
        return False
    if not isinstance(rows, list) or len(rows) != 12:
        return False
    if any(not isinstance(line, str) or len(line) > 96 for line in rows):
        return False
    if any(re.search(r"^\s*[AB]\s*:|[\[\]*()\r\n]|\d", line, re.I) for line in rows):
        return False
    tokens = [
        tuple(re.findall(r"[^\W_]+(?:'[^\W_]+)*", line.casefold().replace('’', "'")))
        for line in rows
    ]
    if not 78 <= sum(map(len, tokens)) <= 102 or any(not 1 <= len(words) <= 14 for words in tokens):
        return False
    if not re.search(r"""[.!?…]["'”’]?$""", rows[-1].strip()):
        return False
    if any(SequenceMatcher(None, a, b).ratio() > .86 for index, a in enumerate(tokens) for b in tokens[:index]):
        return False
    # Allow a setup and callback, while catching shared phrases hidden in otherwise different turns.
    for width, line_limit in ((2, 5), (3, 4)):
        phrase_counts = Counter()
        for words in tokens:
            phrase_counts.update({words[start:start + width] for start in range(len(words) - width + 1)})
        if any(count >= line_limit for count in phrase_counts.values()):
            return False
    return True

def actors_for(request,style):
    from auto_cast import resolve_cast
    return resolve_cast(request['project_dir'],request['project_id'],request['cast'],style,request.get('voices'))

def record(job,actors,script):
    import voice_scene
    names=[a['name'] for a in actors]
    spec={'cast':{a['name']:a['voice'] for a in actors},'lines':[]}
    staged=script.get('speakers')
    for i,line in enumerate(script['lines']):
        name=staged[i]['name'] if staged is not None else names[i%2]
        row=dict(speaker=name,say=line)
        if spec['cast'][name]['backend']=='qwen':
            # Authored premises and writer notes are not voice instructions.
            # Keep the spoken line exact and use the same neutral delivery as staged drafts.
            row.update(delivery='neutral',intensity='natural')
        spec['lines'].append(row)
    save(job/'voice.json',spec)
    update(job,'working','Recording dialogue' if 'voice_cues' in script else 'Recording both performances')
    voice_scene.build(spec,job/'audio')

def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))

def command(args,log,timeout=180):
    with log.open('wb') as stream:
        r=subprocess.run(args,stdout=stream,stderr=subprocess.STDOUT,timeout=timeout,creationflags=subprocess.CREATE_NO_WINDOW)
    if r.returncode:raise RuntimeError('Stage failed. See '+log.name)

def reference(actor,dest):
    # The Style Atlas is a look picker, not the set, pose or cast source.
    # This intentionally uses the existing basic Cast portrait path. It
    # does not stage a new location, synthesize a pose or select a view.
    from auto_cast import prepare_portrait
    prepare_portrait(actor['reference'],dest)
    return 'same person from the Cast reference'

def render(job,row,actor,seed):
    d=job/row['dir']
    pic={}
    if 'cue' in row:
        if ('portraits' not in actor or row['actor_id'] != actor['id'].casefold()
                or str(row['index']) not in actor['portraits']):
            raise ValueError('This picture no longer belongs to the selected voice cue.')
        timing.verify_guide(d,row)
    if 'portraits' in actor:
        pic=actor['portraits'][str(row['index'])]
        if 'cue' in row and (pic.get('coverage') != timing.mode(row)
                or pic['picture_actor_id'] != row['picture_actor_id']):
            raise ValueError('The selected picture is not the intended camera view.')
        source=job/pic['file']
        if hashlib.sha256(source.read_bytes()).hexdigest()!=pic['sha256']:
            raise ValueError("The shot reference changed.")
        shutil.copyfile(source,d/'ref.png')
        if 'cue' in row:
            row['picture_sha256']=pic['sha256']
            if timing.hidden(row):
                return run_conditioned_take(job,row,timing.prompt(row,actor['style_recipe'],pic),seed)
        who=pic['who']
    else:
        who=reference(actor,d/'ref.png')
    style=actor['style_recipe']
    gesture=['Measured speech and a slight brow lift.','An amused, knowing expression.','Thoughtful eyes, a tiny nod.','A small smile at the end.'][row['index']%4]
    if row.get('last',row['index']==11):gesture='A warm half smile after the last word. Hold eye contact.'
    prompt=(f"Single locked portrait. The {who} speaks throughout this shot. Only one person visible. "
        f"{style['name']}. {style['art_direction']} {style['motion']} "
        f"The speaker clearly articulates: {row['text']} Natural jaw movement and lips matching the supplied dialogue. {gesture} "
        "Head angle stays fixed, eyes stay on the conversation partner. Hands stay below frame. "
        "Stable features and lighting. No camera movement, other faces or text.")
    if 'cue' in row or 'orientation' in pic:
        prompt=(f"One actor, {who}. {style['name']}. {style['art_direction']} {style['motion']} "
                f"Match the exact recorded words: {row['text']} "
                "Articulate only during voiced words and rest the lips through pauses. "
                "Keep the original angle, subtle natural breathing and eye movement. No camera zoom or text.")
        if 'orientation' in pic:
            angle=timing.VISIBLE_ANGLES[pic['orientation']]
            prompt+=(f" Preserve the exact approved first-frame composition and {angle} of this speaker. "
                     "Keep their speaking mouth visible. Do not animate speech on any other face. "
                     f"{pic['action']}")
    return run_conditioned_take(job,row,prompt,seed)


def run_conditioned_take(job,row,prompt,seed):
    # A picture-only graph omits both the encoder path and the voice latent.
    # The immutable program guide stays separate, for the locked mix only.
    from auto_retake import file_hash
    d=job/row['dir']
    if shutil.disk_usage(job).free < 50*1024**3+350_000_000:raise RuntimeError('Insufficient render headroom above 50 GiB.')
    provider_idle()
    picture_only=timing.hidden(row)
    graph='src/prepared_picture.dgl' if picture_only else 'src/prepared_dialogue.dgl'
    args=['deps/vulkan/sd-cli.exe','-M','dgl','--script',graph,'--max-vram','10','--attn-type','off,diffusion=flash','--autodl','off']
    values=dict(width=512,height=288,frames=row['frames'],seed=seed,first_path=(d/'ref.png').as_posix())
    if not picture_only:
        values['encoded_path']=(d/'guide.npy').as_posix()
    values['output_path']=(d/'raw.avi').as_posix()
    for k,v in values.items():
        args+=['--dgl-arg',f'{k}={v}']
    args+=['--dgl-input','shot_prompt='+prompt]
    save(d/'job.json',args)
    if 'cue' in row:
        timing.verify_guide(d,row)
        if file_hash(d/'ref.png')!=row['picture_sha256'] or (d/'raw.avi').exists():
            raise ValueError('The shot input or output changed before generation.')
        if picture_only and (d/'guide.npy').exists():
            raise ValueError('This picture-only shot must not contain a speech latent.')
        signature=timing.render_signature(ROOT,d,row)
    command(args+['--check'],d/'check.log')
    command(args,d/'render.log',1400)
    if 'cue' in row:
        if signature!=timing.render_signature(ROOT,d,row):
            raise ValueError('A source changed during generation; prepare fresh previews.')
        receipt=dict(signature,raw_sha256=file_hash(d/'raw.avi'))
        save(d/'picture-receipt.json',receipt)
        return receipt

def allocate_pauses(lengths):
    # Native 24 fps LTX accepts 8k+1 frames up to 121. Favor a longer final reaction.
    minimum=[8]*len(lengths)
    maximum=[min(121-n,36 if i==len(lengths)-1 else 30) for i,n in enumerate(lengths)]
    lo=max(1080,sum(lengths)+sum(minimum))
    hi=min(1200,sum(lengths)+sum(maximum))
    if hi<lo or min(maximum)<8:
        raise ValueError('Dialogue does not fit the 45–50 second performance window.')
    extra=max(lo,min(1140,hi))-sum(lengths)-sum(minimum)
    pad=minimum[:]
    while extra:
        for index in [len(pad)-1,*range(len(pad))]:
            if extra and pad[index]<maximum[index]:
                pad[index]+=1
                extra-=1
    return pad

def guides(job,*,staged=None,actors=None,preview=None):
    cues=read(job/'audio/cues.json')
    with wave.open(str(job/'audio/dialogue.wav')) as f:
        assert (f.getframerate(),f.getsampwidth(),f.getnchannels())==(24000,2,1)
        audio=f.readframes(f.getnframes())
    if staged is not None:
        if len(cues)!=len(staged['lines']) or len(cues)!=len(staged['speakers']):
            raise ValueError('The recorded lines no longer match the selected script.')
        for i,(cue,words,speaker) in enumerate(zip(cues,staged['lines'],staged['speakers']),1):
            # Voice parsing trims outer spaces, not words, interior spacing
            # or punctuation. Keep exact source text in all review evidence.
            if (cue['speaker']!=speaker['name'] or cue['say']!=words.strip()
                    or not 0<=cue['start']<cue['end']<=len(audio)/48000):
                raise ValueError(f'The recording for line {i} does not match the selected words and speaker.')
        cast_slots={a['id'].casefold():i for i,a in enumerate(actors)}
    samples=[audio[2*round(c['start']*24000):2*round(c['end']*24000)] for c in cues]
    # Keep every recorded take at its natural pace; fit the scene with silence.
    lengths=[math.ceil(len(s)/2000) for s in samples]
    pad=None
    if staged is None:
        try:
            pad=allocate_pauses(lengths)
        except ValueError:
            if preview is None:
                raise
            # A total duration preference must not hide a playable preview.
            # The generated path keeps its former final gating if timing is off.
            preview['script_warning']=(preview.get('script_warning','')+
                ' The spoken timing misses the original 45–50-second target. Review and stage your script before Produce.').strip()[:300]
    if pad is None:
        pad=[]
        for i,n in enumerate(lengths,1):
            # This route accepts the script's measured runtime, not the
            # writer's 45–50 s quota. Preserve the native 121-frame cap.
            if n<1:
                raise ValueError(f'No speech was recorded for line {i}.')
            if n>113:
                raise ValueError(f'Line {i} is too long for one speaking shot at normal speed. '
                                 'Split that line into two numbered lines, then stage it again.')
            pad.append(min(121-n,21 if i==len(lengths) else 12))
    timed=timing.schedule(staged,samples,pad) if staged and 'voice_cues' in staged else None
    rows=[]
    for i,(cue,s,n,gap) in enumerate(zip(cues,samples,lengths,pad)):
        name=f'shot-{i+1:02}'
        d=job/name
        d.mkdir(exist_ok=True)
        keep=n+gap
        lead_samples=min(7,gap//3)*1000
        if timed:
            keep, lead_samples, n, exact=timed[i]
        frames=max(9,1+8*math.ceil((keep-1)/8))
        if frames>121:raise ValueError('One line exceeds the supported shot duration.')
        lead=lead_samples//1000
        padded=(bytes(lead_samples*2)+s).ljust(frames*2000,b'\0')
        with wave.open(str(d/'guide.wav'),'wb') as w:
            w.setparams((1,2,24000,0,'NONE','not compressed'))
            w.writeframes(padded)
        row=dict(index=i,dir=name,frames=frames,keep=keep,lead=lead,speech=n,actor=cue['speaker'],text=cue['say'],rate=1.0)
        if staged is not None:
            speaker=staged['speakers'][i]
            row.update(text=staged['lines'][i],actor_id=speaker['id'],
                       actor_slot=cast_slots[speaker['id']],last=i==len(cues)-1)
        if timed:
            row.update(cue=exact, picture_actor_id=timing.subject(exact['coverage'],row['actor_id'],cast_slots),
                       program_sha256=hashlib.sha256((d/'guide.wav').read_bytes()).hexdigest())
        rows.append(row)
    save(job/'timeline.json',rows)
    return rows

def encode_batch(job,rows):
    args=[]
    for r in rows:
        d=job/r['dir']
        timing.verify_guide(d,r)
        if timing.hidden(r):
            continue
        if not (d/'guide.npy').exists():args+=[d/'guide.wav',d/'guide.npy']
    if not args:return
    cache=STUDIO/'cache'
    bootstrap="import runpy,sys;sys.path[:0]=sys.argv[1:4];sys.argv=sys.argv[4:];runpy.run_path(sys.argv[0],run_name='__main__')"
    command([sys.executable,'-B','-c',bootstrap,ROOT/'src',cache/'audio-py',cache/'ltx-audio-cpu/packages/ltx-core/src',ROOT/'src/prepared_guide_encoder.py',ROOT,*args],job/(rows[0]['dir']+'-encode.log'))

MOTION_REJECTED={'camera_only','static_picture','motion_qc_failed'}
MOTION_REVIEW=MOTION_REJECTED|{'unassessed'}
MOTION_RESULTS=MOTION_REVIEW|{'local_motion','not_applicable'}


def check_clip(job,row,*,review_first=False,actual_picture=None):
    import imageio_ffmpeg,numpy as np
    from speaking_motion import inspect_take
    d=job/row['dir']
    if 'cue' in row:
        timing.verify_render(ROOT,d,row,actual_picture)
    ff=imageio_ffmpeg.get_ffmpeg_exe()
    buf=subprocess.check_output([ff,'-v','error','-xerror','-i',d/'raw.avi','-vf','scale=96:54,format=gray','-fps_mode','passthrough','-f','rawvideo','pipe:1'])
    frames=np.frombuffer(buf,np.uint8).reshape((-1,54,96)).astype('f')
    if len(frames)!=row['frames'] or len(frames)<2:
        raise ValueError(f"{d.name} failed frame count validation")
    delta=np.abs(np.diff(frames,axis=0)).mean(axis=(1,2))
    contrast=float(frames.std(axis=(1,2)).min())
    diagnostics=[]
    try:
        save(d/'quality.json',dict(frames=len(frames),mean_change=float(delta.mean()),peak_change=float(delta.max()),minimum_contrast=contrast))
    except OSError:
        diagnostics.append('visual_metrics_unavailable')
    visual_failure=delta.mean()<.15 or delta.max()>42 or contrast<6
    if visual_failure and not review_first:
        raise ValueError(f"{d.name} failed motion or contrast check")
    # The raw take already decoded at the exact required frame count.
    # This optional contact sheet is never the timed/playable preview.
    try:
        command([ff,'-y','-v','error','-i',d/'raw.avi','-vf',f"select=not(mod(n\\,{max(1,(row['keep']-1)//8)})),scale=256:144,tile=3x3",'-frames:v','1','-q:v','2',d/'sheet.jpg'],d/'sheet.log')
    except (OSError,ValueError,RuntimeError,subprocess.SubprocessError):
        diagnostics.append('contact_sheet_unavailable')
    if 'cue' in row:
        evidence=timing.assess(d,row,ff,inspect_take)
        if visual_failure:
            evidence.update(status='motion_qc_failed',reason='Failed visual motion or contrast check.')
    else:
        evidence=(dict(status='motion_qc_failed',reason='Failed visual motion or contrast check.',
                       lip_sync_verified=False) if visual_failure else
                  inspect_take(d,row,ff,picture='solo-speaking'))
    if diagnostics:evidence['diagnostics']=diagnostics
    try:
        save(d/'speech-motion.json',evidence)
    except OSError:
        if not review_first:
            raise
        # The raw take passed the strict decode and frame check above.
        # Fail closed on a malformed/missing dry guide; only this advisory
        # file write may be omitted. Review packaging still seals all media.
        from auto_retake import same_wave_duration
        same_wave_duration(d/'guide.wav',row['frames'],1)
        evidence.setdefault('diagnostics',[]).append('motion_report_unavailable')
    return evidence


class SpeechMotionReview(RuntimeError):
    """The available takes need explicit visual review."""


def shoot(job,actors,rows,*,review_first=False,completed=None):
    for i,r in enumerate(rows):
        if i%4==0:
            try:
                encode_batch(job,rows[i:i+4])
            except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as error:
                if completed is not None:
                    raise RuntimeError(f'Shot {i+1}: could not prepare the next voice guides. {error}') from error
                raise
        update(job,'working',f"LTX 2.5 · Shot {i+1} of {len(rows)} · {r['actor']}")
        prior_camera_only=False
        original_guide_dir=r['dir']
        slot=r.get('actor_slot',i%2)
        actor=actors[slot]
        if 'actor_id' in r and actor['id'].casefold()!=r['actor_id']:
            raise ValueError(f"Line {i+1} no longer matches the selected Cast.")
        for attempt in range(2):
            try:
                receipt=render(job,r,actor,21481+i*37+attempt*913)
                opts={'actual_picture':receipt} if 'cue' in r else {}
                evidence=check_clip(job,r,review_first=review_first,**opts)
                motion_failed=evidence['status'] in MOTION_REJECTED
                still_uncertain=attempt and prior_camera_only and evidence['status']=='unassessed'
                if review_first:
                    # Decodable pictures are a creative choice. In the
                    # review-first route only technical errors may cause the
                    # existing technical retry. Never regenerate for quality.
                    if evidence['status'] in MOTION_REVIEW:
                        r['needs_retake']=True  # persisted compatibility flag; advisory only
                        save(job/'timeline.json',rows)
                        update(job,'working',f"Shot {i+1} is available with a motion note.")
                    if 'motion_report_unavailable' in evidence.get('diagnostics',[]):
                        # Keep the actual result for the in-process packager,
                        # rather than invent a quality verdict from a missing file.
                        r['_motion_evidence']=evidence
                    break
                if motion_failed or still_uncertain:
                    raise SpeechMotionReview('No independent picture motion during voiced speech.')
                break
            except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as error:
                camera_only=isinstance(error,SpeechMotionReview)
                if attempt and camera_only:
                    raise SpeechMotionReview(
                        f"Shot {i+1} ({r['actor']}) needs speech-motion review. "
                        "The original take and one retry remain in the job folder; no film was published."
                    ) from error
                if attempt or not (job/r['dir']/'render.log').exists():
                    if attempt:
                        r['dir']=original_guide_dir
                    if completed is not None:
                        raise RuntimeError(f"Shot {i+1} ({r['actor']}): {error}") from error
                    raise
                prior_camera_only=camera_only
                old=job/r['dir']
                r['dir']+='-retry'
                new=job/r['dir']
                try:
                    new.mkdir()
                    for file in (('guide.wav',) if timing.hidden(r) else ('guide.wav','guide.npy')):
                        shutil.copyfile(old/file,new/file)
                    save(job/'timeline.json',rows)
                    update(job,'working',f'Retrying shot {i+1}: {error}')
                except OSError as setup_error:
                    # An incomplete retry directory is not a usable audio
                    # source. The original guide is still exact and immutable.
                    r['dir']=old.name
                    if completed is None:
                        raise
                    raise RuntimeError(f"Shot {i+1} ({r['actor']}): could not set up its replacement. "
                                       f"{setup_error}") from setup_error
        if completed is not None:
            completed.append(dict(r))

def mix(job,rows):
    """Use the exact voice guides, plus a quiet original felt-key cue and room tone."""
    import numpy as np
    from scipy.signal import butter,sosfilt
    sr=24000
    total=sum(r['keep'] for r in rows)*1000
    signal=np.zeros((total,2),dtype=np.float64)
    rng=np.random.default_rng(411)
    air=sosfilt(butter(2,[100,1600],btype='bandpass',fs=sr,output='sos'),rng.normal(size=(total,2)),axis=0)
    signal+=air*.003
    def key(at,midi,level,side):
        start=int(sr*at)
        if start>=total:return
        t=np.arange(min(total-start,3*sr))/sr
        x=2*np.pi*440*(2**((midi-69)/12))*t
        y=(np.sin(x)+.29*np.sin(x*2.002)+.11*np.sin(x*3.01)*np.exp(-3*t))
        y*=level*(1-np.exp(-95*t))*np.exp(-1.75*t)*np.minimum(1,10*(3-t))
        signal[start:start+len(t)]+=y[:,None]*[1-side,1+side]
    chords=[[50,57,61,64],[47,54,57,62],[43,50,59,61],[45,52,55,61]]
    for i,at in enumerate(np.arange(.03,total/sr-6,4.8)):
        for k,midi in enumerate(chords[i%4]):
            key(at+k*.092,midi,.009 if k else .013,(k-1.5)*.24)
        if i%2==0:key(at+2.38,chords[i%4][-1]+7,.006,.22)
    offset=0
    srt=[]
    # Fade ambience, never a line intentionally cued right at an edit.
    voices=np.zeros_like(signal) if 'cue' in rows[0] else signal
    def tc(sample):
        ms=round(sample/24)
        return f'00:{ms//60000:02}:{ms//1000%60:02},{ms%1000:03}'
    for i,r in enumerate(rows):
        n=r['keep']*1000
        timing.verify_guide(job/r['dir'],r)
        with wave.open(str(job/r['dir']/'guide.wav')) as w:
            x=np.frombuffer(w.readframes(n),'<i2').astype('f')/32768
        if len(x)!=n:raise ValueError('Short guide')
        first=offset+r['lead']*1000
        end=first+r['speech']*1000
        if 'cue' in r:
            first=r['cue']['start_sample']
            end=first+r['cue']['sample_count']
        if first<offset or end>offset+n:raise ValueError('A voice exceeds its shot.')
        pan=.055 if r.get('actor_slot',i%2) else -.055
        voices[offset:offset+n]+=x[:,None]*[1-pan,1+pan]
        srt.append(f"{i+1}\n{tc(first)} --> {tc(end)}\n{r['text']}\n")
        offset+=n
    for i,pitch in enumerate([50,57,62,66,73]):
        key(end/sr+i*.06,pitch,.018,(i-2)*.16)
    signal[:480]*=np.linspace(0,1,480)[:,None]
    signal[-7200:]*=np.linspace(1,0,7200)[:,None]
    if voices is not signal:signal+=voices
    signal*=min(1,.93/max(.001,np.max(np.abs(signal))))
    with wave.open(str(job/'mix.wav'),'wb') as w:
        w.setparams((2,2,sr,0,'NONE','not compressed'))
        w.writeframes(np.rint(signal*32767).astype('<i2').tobytes())
    (job/'film.srt').write_text('\n'.join(srt),encoding='utf8')

def prepare_review(job,rows,*,available=None,warning=None):
    # Preserve the continuous soundtrack as data. Each shot can be watched
    # with its exact audio segment without creating a combined video.
    from auto_retake import record_review
    update(job,'working','Preparing the locked soundtrack and individual shot previews.')
    if not (job/'mix.wav').exists():
        mix(job,rows)
    if available is None and warning is None:
        return record_review(job,rows)
    return record_review(job,rows,available=available,terminal_warning=warning)


def pin_editor_draft(job,script,actors):
    if not all('id' in a and 'name' in a for a in actors):
        return
    cast=[dict(id=a['id'],name=a['name']) for a in actors]
    by_id={a['id'].casefold():a for a in cast}
    script['editor_cast']=cast
    script['editor_speakers']=([by_id[s['id'].casefold()] for s in script['speakers']]
                               if 'speakers' in script else [cast[i%2] for i in range(len(script['lines']))])
    save(job/'script.json',script)


BASIC_DIRECTION_NOTE = 'Scene direction is a planning note. This preview uses basic Cast framing.'

def publish_scene_direction(job,script,actors,*,frame_selection_requested=False):
    """Pin text-only coverage from the exact complete script. No model or image provider."""
    if not isinstance(script,dict) or 'scene_brief' not in script:
        return
    from auto_direction import plan, read_staged_notes
    from scene_brief import fingerprint
    notes=None
    known = script.get('direction_warning','')
    scene_note = script['scene_brief']['warning']
    explicit=any(t.get('coverage') in timing.HIDDEN for t in script.get('voice_cues',{}).get('turns',[]))
    framing=('Camera choices follow the staged lines; review their movement in the previews.'
             if explicit or frame_selection_requested else BASIC_DIRECTION_NOTE)
    warnings = [known, scene_note if scene_note != known else '', framing]
    if 'staged_draft' in script:
        try:
            notes=read_staged_notes(job.parent.parent,script)
        except (OSError,ValueError,TypeError,KeyError):
            warnings.append('Saved visual notes could not be verified and were not applied.')
    try:
        # The receipt is deterministic and advisory. The legacy fallback
        # below still uses basic Cast framing, not generated first frames.
        seed=int(fingerprint(script['scene_brief'])[:7],16)
        coverage=plan(script,actors,notes=notes,seed=seed)
        save(job/'scene-direction.json',coverage)
        script['scene_direction_sha256']=coverage['plan_sha256']
    except (OSError,ValueError,TypeError,KeyError):
        warnings.append('Coverage could not be verified. Your dialogue is unchanged.')
    script['direction_warning']=' '.join(note for note in warnings if note)[:320].rstrip()
    save(job/'script.json',script)

def early_preview(job,script,actors):
    from auto_retake import record_script_preview
    pin_editor_draft(job,script,actors)
    if (job/'script.json').is_file():
        record_script_preview(job)


RANDOM_STYLES=('impasto-painting','clay-animation','graphic-novel','stylized-realism','watercolor','cel-shading','film-noir','chiaroscuro')

def preflight(*,needs_writer=True,needs_recording=True):
    import imageio_ffmpeg
    from importlib.util import find_spec
    modules=('torch','scipy')+(('onnxruntime','tokenizers') if needs_recording else ())
    if not all(find_spec(m) for m in modules):
        raise RuntimeError('The Python voice or motion runtime is incomplete.')
    assets=ROOT/'assets'
    required=[ROOT/'deps/vulkan/sd-cli.exe',ROOT/'src/prepared_dialogue.dgl',ROOT/'src/prepared_guide_encoder.py',
              Path(imageio_ffmpeg.get_ffmpeg_exe()),
              STUDIO/'cache/audio-py/safetensors/__init__.py',
              STUDIO/'cache/ltx-audio-cpu/packages/ltx-core/src/ltx_core/model/audio_vae/__init__.py']
    if needs_recording:
        required+=[assets/'acting'/f for f in ('config.json','vocab.json','merges.txt','text_embed.onnx','codec_embed.onnx','talker_cache.onnx','code_predictor.onnx','residual_embed.onnx','tok_decoder.onnx')]
    required+=[assets/'ltx-test'/f for f in ('transformer.gguf','encoder.gguf','audio-vae.safetensors','video-vae.safetensors')]
    if needs_writer:
        import planner
        model=planner._QWEN if os.environ.get('ODDTAKE_LOCAL_WRITER_MODEL','').lower()=='qwen' else planner.model
        required += [planner.server,model]
    for file in required:
        if not file.is_file():raise FileNotFoundError('Missing local production asset: '+str(file))

def freeze(job,actors,*,staged=None,coverage_sha256=None,imported_picture=None):
    frozen=[]
    for i,actor in enumerate(actors):
        source=Path(actor['reference'])
        snap=job/f'actor-{i}{source.suffix}'
        shutil.copyfile(source,snap)
        if hashlib.sha256(snap.read_bytes()).hexdigest()!=actor['reference_sha256']:
            raise ValueError('Cast sheet changed. Please start again.')
        actor=dict(actor,reference=snap,portraits={})
        indices=(range(i,12,2) if staged is None else
                 [k for k,s in enumerate(staged['speakers']) if s['id']==actor['id'].casefold()])
        indices=tuple(indices)
        if indices or (staged and 'voice_cues' in staged):
            # One identical image per Cast identity, regardless of style,
            # shot index, or generated-versus-staged script source.
            dest=job/f'portrait-actor-{i}.png'
            who=reference(actor,dest)
            pinned=dict(file=dest.name,who=who,sha256=hashlib.sha256(dest.read_bytes()).hexdigest())
            actor['portraits']={str(index):pinned for index in indices}
            if staged and 'voice_cues' in staged:
                actor['cast_portrait']=pinned
        frozen.append(dict(actor,reference=snap.name))
    if staged and 'voice_cues' in staged:
        timing.bind_frames(job,staged,frozen,coverage_sha256)
    if imported_picture is not None:
        from auto_picture_reference import apply_picture
        save(job/'production-reference-input.json',apply_picture(job,frozen,imported_picture))
    save(job/'actors.json',frozen)
    if imported_picture is not None:
        return frozen
    if staged and 'voice_cues' in staged and (coverage_sha256 is not None or
            any(t.get('coverage') in timing.HIDDEN for t in staged['voice_cues']['turns'])):
        save(job/'coverage-input.json',dict(schema='oddtake-direct-coverage',version=1,
            mode='explicit-camera', style_input='text-recipe-only', coverage_sha256=coverage_sha256,
            cast_sha256=hashlib.sha256((job/'actors.json').read_bytes()).hexdigest()))
        return frozen
    save(job/CAST_INPUT_RECEIPT,dict(schema='oddtake-basic-cast-conditioning',version=1,
        mode='cast-sheet-portrait',style_input='text-recipe-only',
        background_prepared=False,camera_angle_prepared=False,
        actors=[dict(id=a['id'],sheet_sha256=a['reference_sha256']) for a in frozen]))
    return frozen

def run(request,job):
    project=Path(request['project_dir'])
    staged='staged_draft' in request
    if 'coverage_sha256' in request:
        from auto_staged_draft import SHA
        if not staged or not isinstance(request['coverage_sha256'],str) or not SHA.fullmatch(request['coverage_sha256']):
            raise ValueError('Stage the script and select its reviewed camera views together.')
    if staged:
        from auto_staged_draft import local_project, _ordinary, _uuid
        project=local_project(project)
        if _uuid(request['project_id'])!=_uuid(project.name) or job.parent!=project/'automatic-production':
            raise ValueError('Choose this named project and its own new preview folder.')
        _uuid(job.name)
        _ordinary(job.parent,directory=True)
    if job.parent.resolve()!=(project.resolve()/'automatic-production') or job.parent.is_symlink():
        raise ValueError('Choose an output under the selected project.')
    job.mkdir(exist_ok=False)
    rows=[]
    completed=[]
    bound=None
    imported_picture=None
    try:
        update(job,'working','Checking cast, voices and motion models')
        if 'media_references' in request:
            from auto_picture_reference import validate_request
            validate_request(request['media_references'])
            if not staged:
                raise ValueError('Stage the script and cast before choosing the first speaking frame.')
            if 'coverage_sha256' in request:
                raise ValueError('Choose either a first-shot picture or the reviewed per-shot frame set.')
        if 'bindings_sha256' in request and not staged:
            raise ValueError('Stage the script before choosing its exact recordings.')
        style=request['style']
        scene_types=request.get('scene_types')
        if scene_types is not None:
            from auto_direction import _types
            scene_types=_types(scene_types)
        if style=='random':style=secrets.choice(RANDOM_STYLES)
        if staged:
            from auto_staged_draft import load as load_staged, snapshot
            script,source=load_staged(ROOT,project,request['project_id'],request['cast'],request['staged_draft'])
            # Native validation already proved the exact named Cast and words.
            # Do not hide that script if scenery, sheets or voices are missing.
            meta,_=snapshot(project,script['staged_draft'])
            from scene_brief import bind
            from dialogue_brief import parse_brief
            scene_hint=request.get('scene_premise','')
            if type(scene_hint) is not str or len(scene_hint)>500:
                raise ValueError('The staged scene hint must be at most 500 characters.')
            typed=parse_brief(scene_hint, cast=tuple(actor["name"] for actor in meta['cast'])) if scene_hint.strip() else None
            script["scene_brief"]=bind(typed.main if typed else "", typed.direction if typed else "",
                                       scene_types, staged=True, inherited=meta.get("scene_brief"))
            (job/'source-dialogue.txt').write_bytes(source)
            if note:=script["scene_brief"]["warning"]:
                script["direction_warning"]=note
            save(job/'script.json',script)
            early_preview(job,script,meta['cast'])
            if 'media_references' in request:
                from auto_picture_reference import load_picture
                imported_picture=load_picture(project,script,request['media_references'])
            if 'bindings_sha256' in request:
                from auto_staged_draft import load_bound_audio
                bound=load_bound_audio(ROOT,project,script,request['bindings_sha256'])
        actors=actors_for(request,style)
        save(job/'request.json',request)
        if staged:
            recording_options={'needs_recording':False} if bound is not None else {}
            preflight(needs_writer=False,**recording_options)
        else:
            preflight()
        with ExitStack() as locks:
            for folder in (STUDIO,ROOT):locks.enter_context(execution_lock(folder))
            provider_idle()
            if shutil.disk_usage(job).free<50*1024**3+650_000_000:raise RuntimeError('Free more disk space before generation.')
            if staged:
                snapshot(project,script['staged_draft'])
                note=script["scene_brief"]["warning"]
                update(job,'working','Using your exact staged script and Cast. No rewriting.' + (' ' + note if note else ''))
                expected={actor['id'].casefold():actor['name'] for actor in actors}
                if any(expected.get(s['id'])!=s['name'] for s in script['speakers']):
                    raise ValueError('The selected Cast changed. Stage your script again.')
                direction_options=({'frame_selection_requested':True}
                                   if 'coverage_sha256' in request or imported_picture is not None else {})
                publish_scene_direction(job,script,actors,**direction_options)
                early_preview(job,script,actors)
                picture_options={}
                if 'coverage_sha256' in request:
                    if 'voice_cues' not in script:raise ValueError('Stage the shot choices again.')
                    picture_options['coverage_sha256']=request['coverage_sha256']
                if imported_picture is not None:
                    picture_options['imported_picture']=imported_picture
                frozen=freeze(job,actors,staged=script,**picture_options)
                if imported_picture is not None:
                    update(job,'working','Using the reviewed picture as Shot 1’s starting frame.')
                if bound is not None:
                    from auto_staged_draft import stage_bound_audio
                    update(job,'working','Using the exact saved voice recordings. No new voices.')
                    stage_bound_audio(job/'audio',script,bound)
                else:
                    record(job,actors,script)
                rows=guides(job,staged=script,actors=actors)
                snapshot(project,script['staged_draft'])
            else:
                update(job,'working','Writing and editing the dialogue')
                writing_options=dict(on_draft=lambda draft:early_preview(job,draft,actors))
                if scene_types:
                    writing_options['scene_types']=scene_types
                script=writer(job,request.get('premise',''),[a['name'] for a in actors],
                              secrets.randbelow(9999999),**writing_options)
                if isinstance(script,dict) and 'scene_brief' in script:
                    publish_scene_direction(job,script,actors)
                    early_preview(job,script,actors)
                frozen=freeze(job,actors)
                record(job,actors,script)
                rows=guides(job,preview=script)
                if isinstance(script,dict) and script.get('script_warning'):
                    early_preview(job,script,actors)
            if actors!=actors_for(request,style):raise RuntimeError('The selected cast changed. Please start again.')
            try:
                shoot(job,frozen,rows,review_first=True,completed=completed)
            except SpeechMotionReview:
                raise
            except Exception as error:
                # The shared execution locks are still held while earlier
                # technically valid media is safely packaged for review only.
                try:
                    msg=str(error)[:210] or 'A shot did not finish.'
                    if completed:
                        prepare_review(job,rows,available=completed,warning=msg)
                    else:
                        from auto_retake import record_script_preview
                        record_script_preview(job,msg)
                except (OSError,ValueError,RuntimeError,subprocess.SubprocessError):
                    pass  # The outer block retains the precise original failure.
                raise
            if prepare_review(job,rows) is False:
                return 1
        return 0
    except SpeechMotionReview as e:
        update(job,'blocked',str(e))
        return 1
    except Exception as e:
        (job/'error.log').write_text(traceback.format_exc(),encoding='utf8')
        msg=str(e)[:250] or 'Production failed. Check error.log.'
        progress=read(job/'progress.json')
        if progress.get('status')=='review_partial':
            return 1
        if (job/'script.json').is_file():
            from auto_retake import record_script_preview
            try:
                record_script_preview(job,msg)
                return 1
            except (OSError,ValueError,RuntimeError):
                pass
        update(job,'failed',msg)
        return 1

def main(args):
    if len(args)!=2:raise ValueError('Expected REQUEST.json and a new output directory.')
    return run(read(Path(args[0])),Path(args[1]))
