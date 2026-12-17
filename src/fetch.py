"""Private optional comparison kit, one copy, no HF cache. Run from project root."""
import json, subprocess, hashlib, pathlib, time, concurrent.futures as cf, sys, shutil
P=pathlib.Path
def curl(url,*args):
    return subprocess.check_output(['curl.exe','-fsSL','--max-time','120','--retry','2',*args,url])
def fetch(url,target,n,sha,chunk=64<<20):
    p=P(target)
    if p.exists() and p.stat().st_size==n and hashlib.file_digest(p.open('rb'),'sha256').hexdigest()==sha: return
    tmp=p.with_suffix(p.suffix+'.part')
    stamp=time.time()
    if not tmp.exists(): tmp.touch()
    if shutil.disk_usage('.').free < n+8000000000: raise IOError('free disk reserve')
    def part(start):
        end=min(n,start+chunk)-1
        data=curl(url,'-r',f'{start}-{end}')
        if len(data)!=end-start+1:raise IOError(f'bad range {start} {len(data)}')
        return data
    with tmp.open('ab') as f, cf.ThreadPoolExecutor(3) as pool:
        start=tmp.stat().st_size
        for i in range(start,n,3*chunk):
            for data in pool.map(part,range(i,min(n,i+3*chunk),chunk)):
                f.write(data)
            print(target,f.tell(),n,round(time.time()-stamp,1),flush=True)
    if tmp.stat().st_size != n:
        raise IOError('Download size check failed; the target was not replaced.')
    with tmp.open('rb') as f:
        actual = hashlib.file_digest(f, 'sha256').hexdigest()
    if actual != sha:
        raise IOError('Download checksum check failed; the target was not replaced.')
    tmp.replace(p)
if __name__=='__main__':
    P('assets/wan').mkdir(exist_ok=True)
    if 'bin' in sys.argv:
        fetch('https://github.com/leejet/stable-diffusion.cpp/releases/download/master-1234-066b4a5/sd-master-066b4a5-bin-win-vulkan-x64.zip','temp/vulkan.zip',32650228,'6ceedac9e7111b5da6acd6268e95e8b7f0937f7dbbdb9ffb1e1cf6add449e56c',4<<20)
        sys.exit()
    manifest=json.loads(P('proof/weights.json').read_text())
    if sum(item[2] for item in manifest) >= 16000000000:
        raise IOError('Optional video kit exceeds its download limit.')
    present=sum(p.stat().st_size for p in P('.').rglob('*') if p.is_file() and P('assets/wan') not in p.parents)
    if present+sum(item[2] for item in manifest)+8300000000>=30000000000:raise IOError('Not enough budget for optional video kit')
    for item in manifest:fetch(*item)
