"""Offline studio entry point. Each invocation writes one independent production."""
import time
from pathlib import Path
import sys,os,json,shutil,re,hashlib,subprocess,msvcrt,datetime
root=Path(__file__).resolve().parent

if __name__ == '__main__' and sys.argv[1:2] == ['--one-prompt']:
    sys.path.insert(0, str(root / 'src'))
    from one_prompt import cli
    sys.exit(cli(root, sys.argv[2:]))

if __name__ == '__main__' and sys.argv[1:2] == ['--silent-reaction']:
    sys.path.insert(0, str(root / 'src'))
    from silent_reaction import cli
    sys.exit(cli(root, sys.argv[2:]))

# Reviewed picture binding is an explicit CPU-only Production action.
if __name__ == '__main__' and sys.argv[1:2] == ['--production-picture-inputs']:
    sys.path.insert(0, str(root / 'src'))
    from production_picture_inputs import cli
    sys.exit(cli(root, sys.argv[2:]))

# Named voice consumes the current staged script; no legacy cast defaults.
if __name__ == '__main__' and sys.argv[1:2] == ['--named-voice-turns']:
    sys.path[:0] = [str(root / 'src'), str(root / 'deps')]
    from named_voice_turns import cli
    sys.exit(cli(root, sys.argv[2:]))

# Timing-only Production playback never reaches legacy generation.
if __name__ == '__main__' and sys.argv[1:2] == ['--production-timing-preview']:
    sys.path.insert(0, str(root / 'src'))
    from production_timing_preview import cli
    sys.exit(cli(root, sys.argv[2:]))

# The explicit Production check is model-free and cannot reach legacy dispatch.
if __name__ == '__main__' and sys.argv[1:2] == ['--production-readiness']:
    sys.path.insert(0, str(root / 'src'))
    from production_readiness import cli
    sys.exit(cli(root, sys.argv[2:]))

# A separate opt-in route never reaches the legacy premise writer.
if __name__ == '__main__' and sys.argv[1:2] == ['--prepared-generate']:
    sys.path.insert(0, str(root / 'src'))
    from prepared_generation import cli
    sys.exit(cli(root, sys.argv[2:]))

# Explicit prepared paths are read-only native checks. They cannot reach
# the legacy premise writer, render lock, models or encoder.
if __name__=='__main__' and sys.argv[1:2] in (['--prepared-scene'], ['--prepared-schedule']):
    sys.path.insert(0, str(root / 'src'))
    try:
        from production_scene_worker import scene_preparation_worker
        checker = scene_preparation_worker(root)
    except (ImportError, OSError, ValueError):
        print('Native prepared-scene checker is not built or not installed. See native/scene-preparation/README.md.',file=sys.stderr)
        sys.exit(2)
    try:
        operation='schedule-shots' if sys.argv[1]=='--prepared-schedule' else 'qualify'
        sys.exit(subprocess.run([str(checker),operation,*sys.argv[2:]]).returncode)
    except OSError as error:
        print(f'Could not start the native prepared-scene checker: {error}',file=sys.stderr)
        sys.exit(2)

os.chdir(root)
for d in ['temp','runs','output','cache']:Path(d).mkdir(exist_ok=True)
os.environ.update(TEMP=str(root/'temp'),TMP=str(root/'temp'),HF_HOME=str(root/'cache'),HF_HUB_OFFLINE='1')
sys.dont_write_bytecode=True
sys.path[:0]=[str(root/'deps'),str(root/'src')]
if __name__ == '__main__' and sys.argv[1:2] == ['--auto-produce']:
    from auto_produce import main as auto_main
    sys.exit(auto_main(sys.argv[2:]))

if __name__ == '__main__' and sys.argv[1:2] == ['--auto-retake']:
    from auto_retake import main as auto_retake_main
    sys.exit(auto_retake_main(sys.argv[2:]))

def save(file,obj):file.write_text(json.dumps(obj,indent=2,ensure_ascii=False),encoding='utf8')
MINIMUM_FREE_BYTES=50_000_000_000
def require_render_space(reserve=1_500_000_000):
    free=shutil.disk_usage(root).free
    if free-reserve<MINIMUM_FREE_BYTES:
        raise RuntimeError('Not enough disk space to render while keeping 50 GB free.')
def launch(idea):
    begin=time.perf_counter()
    def elapsed():return round(time.perf_counter()-begin,3)
    import planner
    lock=Path('temp/studio.lock').open('a+b')
    try:msvcrt.locking(lock.fileno(),msvcrt.LK_NBLCK,1)
    except OSError:raise RuntimeError('One film is already rendering. Let it finish first.')
    if not idea or len(idea)>800:raise ValueError('Use a short English premise of 1 to 800 characters.')
    studio=sum(p.stat().st_size for p in root.rglob('*') if p.is_file())
    require_render_space()
    key=datetime.datetime.now().strftime('%Y%m%d-%H%M%S')
    folder=Path('runs')/key;folder.mkdir()
    print('Production',key,flush=True)
    stats=dict(id=key,idea=idea,studio_before=studio,clock='perf_counter, seconds from submitted premise',phases={})
    stamp=0
    def mark(tag):
        nonlocal stamp
        now=elapsed();stats['phases'][tag]=round(now-stamp,3);stamp=now
        save(folder/'timing.json',stats)
        print(tag,stats['phases'][tag],'s',flush=True)
    save(folder/'request.json',dict(idea=idea))
    try:
        from writer import write
        mark('startup')
        spec=write(idea,folder)
        stats['title']=spec['title'];stats['takes']=len(list(folder.glob('take*.json')))
        mark('planning_including_retries')
        from backdrop import paint
        print('Painting the location...',flush=True)
        paint(spec,folder)
        mark('painting')
        from score import compose
        mouth=compose(spec,folder)
        stats.update(duration=spec['duration'],frames=spec['frames'],words=sum(len(l['say'].split()) for l in spec['lines']))
        mark('voices_music_edit')
        from camera import film
        film(spec,folder,mouth)
        mark('staging_render_encode')
        title=re.sub('[^a-zA-Z0-9 -]','',spec['title']).strip()[:60] or 'Film'
        staged=folder/'new.mp4'
        out=Path('output')/(key+' - '+title+'.mp4')
        import imageio_ffmpeg
        ff=imageio_ffmpeg.get_ffmpeg_exe()
        progress=folder/'decode.progress'
        with (folder/'decode.log').open('wb') as log:
            subprocess.run([ff,'-nostdin','-hide_banner','-nostats','-xerror','-progress',str(progress),
                            '-i',str(staged),'-map','0:v:0','-map','0:a:0','-af','volumedetect',
                            '-f','null','-'],stderr=log,check=True)
        input_log=(folder/'decode.log').read_text(errors='replace').partition('Stream mapping:')[0]
        video_ok=re.search(r'^\s*Stream #0:\d+[^:\r\n]*:\s*Video:\s+h264\b[^\r\n]*\b1280x720\b',input_log,re.M)
        audio_ok=re.search(r'^\s*Stream #0:\d+[^:\r\n]*:\s*Audio:\s+aac\b',input_log,re.M)
        progress_log=progress.read_text(encoding='ascii',errors='replace') if progress.exists() else ''
        progress_blocks=progress_log.strip().split('progress=continue')
        last_progress=progress_blocks[-1].strip()
        frames=re.findall(r'^frame=\s*(\d+)\s*$',last_progress,re.M)
        if not (video_ok and audio_ok and last_progress.splitlines()[-1:]==['progress=end']
                and len(frames)==1 and int(frames[0])==spec['frames']):
            raise ValueError(f'Decode verification failed: expected 1280x720 H.264, AAC and {spec["frames"]} frames. See decode.log and decode.progress.')
        with staged.open('rb') as film_data:
            stats.update(verified_s=elapsed(),bytes=staged.stat().st_size,
                         sha256=hashlib.file_digest(film_data,'sha256').hexdigest())
        def tc(x):
            ms=round(x*1000)
            return f'00:{ms//60000:02}:{ms//1000%60:02},{ms%1000:03}'
        staged_sub=folder/'captions.srt'
        staged_sub.write_text('\n\n'.join(f"{i+1}\n{tc(l['at'])} --> {tc(l['end'])}\n{l['say']}" for i,l in enumerate(spec['lines']))+'\n',encoding='utf8')
        with (folder/'review.log').open('wb') as log:
            subprocess.run([ff,'-nostdin','-loglevel','error','-i',str(staged),'-vf',
                            f"fps=12/{spec['duration']},scale=480:270,tile=3x4",'-frames:v','1',
                            '-q:v','2','-update','1','-y',str(folder/'frames.jpg')],stderr=log,check=True)
        out_sub=out.with_suffix('.srt')
        if out.exists() or out_sub.exists():
            raise FileExistsError(f'Cannot publish without replacing an existing film or captions: {out}')
        # Both directories are in this workspace. A hard link publishes a complete file
        # without an overwrite window, even if a destination appears after the check.
        os.link(staged_sub,out_sub)
        try:
            os.link(staged,out)
        except BaseException:
            # Only undo the caption link created for this run, never an existing output.
            try:
                if out_sub.samefile(staged_sub):out_sub.unlink()
            except OSError as exc:
                stats['caption_rollback_error']=str(exc)
            raise
        for scratch in (staged,staged_sub,folder/'mix.wav'):
            try:scratch.unlink(missing_ok=True)
            except OSError as exc:stats.setdefault('cleanup_warnings',[]).append(f'{scratch.name}: {exc}')
        stats.update(playable_s=elapsed(),file=str(out))
        mark('verification_and_extras')
        print('Playable',out.resolve(),stats['playable_s'],'s',flush=True)
        print('Verified',stats['frames'],'frames,',stats['duration'],'seconds.',flush=True)
        return out
    except Exception as e:
        stats.update(error=str(e),elapsed=elapsed())
        save(folder/'timing.json',stats);raise
    finally:lock.close()
if __name__=='__main__':
    if sys.argv[1:2]==['--dialogue-script']:
        from dialogue_script_request import main as dialogue_script
        sys.exit(dialogue_script(sys.argv[2:]))
    if sys.argv[1:2]==['--rewrite-line']:
        from dialogue_rewrite import main as rewrite_line
        sys.exit(rewrite_line(sys.argv[2:]))
    if sys.argv[1:2]==['--voice-scene']:
        from voice_scene import main as voice_scene
        require_render_space(10_000_000)
        voice_scene(sys.argv[2:])
        sys.exit(0)
    if sys.argv[1:2]==['--stage-take']:
        from stage_take import main as stage_take
        stage_take(sys.argv[2:])
        sys.exit(0)
    if sys.argv[1:2]==['--motion-take']:
        from local_motion import main as motion_take
        lock=Path('temp/studio.lock').open('a+b')
        try:
            msvcrt.locking(lock.fileno(),msvcrt.LK_NBLCK,1)
            motion_take(sys.argv[2:])
        finally:
            lock.close()
        sys.exit(0)
    # Installed GUI bridge: unknown commands must not start a development fallback.
    if (root / 'ODDTAKE.release').is_file():
        print('Unsupported ODDTAKE command. Open the installed desktop application.', file=sys.stderr)
        sys.exit(2)
    prompt=' '.join(sys.argv[1:]).strip() or input('Describe a short comedy in English: ').strip()
    mode,idea=(prompt.split(maxsplit=1)+['',''])[:2]
    if mode=='--acting':
        from closeup import run
        sys.exit(run(idea))
    if mode in ('--write','--conversation','--relationship'):
        if mode=='--relationship':
            from relationship import write as generate_script
        elif mode=='--conversation':
            from conversation import write as generate_script
        else:
            from writer import write_short as generate_script
        idea=idea.strip()
        if not idea:sys.exit('Supply a premise after '+mode)
        folder=Path('runs')/datetime.datetime.now().strftime('writing-%Y%m%d-%H%M%S-%f')
        folder.mkdir()
        print(folder,flush=True)
        with Path('temp/studio.lock').open('a+b') as lock:
            try:msvcrt.locking(lock.fileno(),msvcrt.LK_NBLCK,1)
            except OSError:sys.exit('One ODDTAKE job is already using the render slot.')
            result=generate_script(idea,folder)
        print(json.dumps(result,indent=2))
        sys.exit(0 if result['status']=='draft' else 3)
    if prompt.split(maxsplit=1)[:1]==['--minibar']:
        from reversal import run
        sys.exit(run(prompt[len('--minibar'):].strip()))
    if sys.argv[1:2]==['--beat']:
        from beat import run
        sys.exit(run(' '.join(sys.argv[2:])))
    if prompt in ('--plate','--plate --proof'):
        import runpy,imageio_ffmpeg
        clock=time.perf_counter
        start=clock()
        lock=Path('temp/studio.lock').open('a+b')
        msvcrt.locking(lock.fileno(),msvcrt.LK_NBLCK,1)
        if '--proof' in sys.argv:
            runpy.run_path('reel/shot.py')
        else:
            out=Path('output/Plate Service.mp4')
            if out.exists():raise FileExistsError(out)
            require_render_space()
            runpy.run_path('reel/sound.py')
            voices=clock()
            take=runpy.run_path('reel/shot.py')
            encoded=clock()
            ff=imageio_ffmpeg.get_ffmpeg_exe()
            log=subprocess.run([ff,'-nostdin','-hide_banner','-xerror','-i',str(out),'-af','volumedetect','-f','null','-'],stderr=subprocess.PIPE,check=True).stderr.decode(errors='replace')
            Path('reel/decode.log').write_text(log)
            if '720x1280' not in log or 'Audio: aac' not in log or not re.search(r'frame=\s*'+str(take['f']+1)+r'\s',log):raise ValueError('Decode failed')
            stats=dict(startup_and_audio=voices-start,render_encode=encoded-voices,prepared_to_playable=encoded-start,verified=clock()-start,gpu=take['ctx'].info['GL_RENDERER'],bytes=out.stat().st_size,sha256=hashlib.file_digest(out.open('rb'),'sha256').hexdigest())
            save(Path('reel/measurement.json'),stats)
            print(stats)
    else:launch(prompt)
