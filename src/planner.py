"""Launch an isolated, short-lived local inference process. No model downloads."""
import time, os, subprocess, socket, secrets, json, urllib.request, urllib.error
from pathlib import Path
from contextlib import contextmanager
home=Path.home()/'.lmstudio'
server=home/'extensions/backends/llama.cpp-win-x86_64-vulkan-avx2-2.86.1/llama-server.exe'
model=home/'models/PocketAiHub/Ornith-1.5-9B-Abliterated-GGUF/Ornith-1.5-9B-Abliterated-Q6_K.gguf'
_QWEN=home/'models/Qwen/Qwen3-14B-GGUF/Qwen3-14B-Q5_K_M.gguf'
@contextmanager
def local(folder):
    variant=os.environ.get('ODDTAKE_LOCAL_WRITER_MODEL','ornith').casefold()
    if variant not in ('ornith','qwen'):
        raise ValueError('Select an installed writer model: ornith or qwen')
    selected=model if variant=='ornith' else _QWEN
    if not selected.is_file():
        raise FileNotFoundError('The selected local writer model is not installed')
    (folder/'writer-runtime.json').write_text(json.dumps({'model':variant,'weights':selected.name},indent=2),
                                            encoding='utf-8')
    with socket.socket() as sock:
        sock.bind(('127.0.0.1',0))
        port=sock.getsockname()[1]
    key=secrets.token_hex(24)
    client=urllib.request.build_opener(urllib.request.ProxyHandler({}))
    def api(path,data=None,timeout=180):
        req=urllib.request.Request('http://127.0.0.1:'+str(port)+path,data=None if data is None else json.dumps(data).encode(),headers={'Authorization':'Bearer '+key,'Content-Type':'application/json'})
        try:
            with client.open(req,timeout=timeout) as response:return json.load(response)
        except urllib.error.HTTPError as e:
            if e.code!=503:raise ValueError(e.read().decode()[:600]) from None
            raise
    metrics=[]
    def request_json(sys,user,schema=None,tokens=1300,temperature=.77,seed=37):
        data={'model':'studio','messages':[{'role':'system','content':sys},{'role':'user','content':user}], 'max_tokens':tokens,'temperature':temperature,'seed':seed,'stream':False,'top_p':.93,'chat_template_kwargs':{'enable_thinking':False}}
        if schema:data['response_format']={'type':'json_object','schema':schema}
        resp=api('/v1/chat/completions',data)
        choices=resp.get('choices') if isinstance(resp,dict) else None
        if not isinstance(choices,list) or not choices or not isinstance(choices[0],dict):
            raise json.JSONDecodeError('Local model reply has no usable completion choice', '', 0)
        choice=choices[0]
        finish=choice.get('finish_reason')
        if schema and finish=='length':
            raise json.JSONDecodeError('Structured reply hit the output token limit', '', 0)
        message=choice.get('message')
        msg=message.get('content') if isinstance(message,dict) else None
        if not isinstance(msg,str) or not msg.strip():
            raise json.JSONDecodeError('Local model reply has missing or invalid message content', '', 0)
        value=json.loads(msg) if schema else msg
        metrics.append({'usage':resp.get('usage',{}),'timings':resp.get('timings',{}),'finish':finish})
        (folder/'inference.json').write_text(json.dumps(metrics,indent=2))
        return value
    def ask(sys,user,schema=None,tokens=1300,temperature=.77,seed=37):
        for attempt in range(3):
            try:
                note='' if not attempt else '\nOutput valid, concise JSON. One short sentence each. No lists inside strings.'
                return request_json(sys,user+note,schema,min(3200,tokens+attempt*550),max(.28,temperature-.19*attempt),seed+attempt*1559)
            except json.JSONDecodeError:
                if attempt==2:raise
                print('Automatically retrying incomplete structured reply',flush=True)
    with (folder/'runtime.log').open('w',encoding='utf8') as log:
        proc=subprocess.Popen([str(server),'-m',str(selected),'-ngl','99','--offline','--no-mmproj','--no-webui','--host','127.0.0.1','--port',str(port),'--api-key',key,'--reasoning','off','--ctx-size','8192','--parallel','1','--no-warmup','--no-slots'],stdout=log,stderr=log,creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            start=time.monotonic()
            while time.monotonic()-start<90:
                if proc.poll()!=None:raise RuntimeError('Local inference startup failed. See runtime.log')
                try:
                    if api('/health',timeout=2).get('status')=='ok':break
                except (OSError,urllib.error.URLError):time.sleep(.25)
            else:raise TimeoutError('Local model startup timed out')
            print('Local director ready after %.2f s'%(time.monotonic()-start),flush=True)
            yield ask
        finally:
            if proc.poll()==None:proc.terminate()
            proc.wait(20)
if __name__=='__main__':
    with local(Path('temp')) as ask:
        print(ask('Return JSON.','Invent a funny title for a space laundromat and a one sentence premise.',{'type':'object','properties':{'title':{'type':'string'},'premise':{'type':'string'}},'required':['title','premise'],'additionalProperties':False},170))
