"""English CustomVoice inference for the pinned cpu_int4 ONNX export."""
import json
from pathlib import Path
import numpy as np

DIRECTION = {
    'neutral':'',
    'whisper':'用极轻的耳语悄悄说，像在耳边偷偷说秘密，全程只有气声，不振动声带。',
    'scream':'用尽全力冲着远处的人大声尖叫着喊出来！情绪爆发，声音嘶哑，极度急迫！',
    'sceptical':"Speak softly in natural conversational American English, with quiet disbelief. One quick breath, a slight incredulous catch in your voice, then let it fall away.",
    'scared':'Speak in a quiet, trembling, frightened voice with a hitch in your breath.',
    'deadpan':'Deliver the joke absolutely straight, dry and unimpressed.',
    'awkward':'Self-conscious, with a hesitant pause and a strained smile.',
    'nervous':'Anxious and breathless, rushing the ending.',
    'annoyed':'Irritated and impatient, clipped consonants, barely holding back.',
    'relieved':'Release the tension in a soft, grateful, relieved exhale.',
    'excited':'Bursting with infectious excitement, quick with bouncing emphasis.',
    'sincere':'Warm and earnest, speaking carefully from the heart.',
    'confused':'Sound genuinely puzzled, falter then lift the ending.',
}

class Voice:
    def __init__(self,root=Path('assets/acting')):
        import onnxruntime as ort
        from tokenizers import Tokenizer, models, pre_tokenizers
        self.bpe=Tokenizer(models.BPE.from_file(str(root/'vocab.json'),str(root/'merges.txt')))
        self.bpe.pre_tokenizer=pre_tokenizers.ByteLevel(add_prefix_space=False)
        self.cfg=json.loads((root/'config.json').read_text())
        opts=ort.SessionOptions()
        opts.intra_op_num_threads=5
        opts.add_session_config_entry('session.intra_op.allow_spinning','0')
        self.net={n:ort.InferenceSession(str(root/(n+'.onnx')),opts,providers=['CPUExecutionProvider'])
                  for n in 'text_embed codec_embed talker_cache code_predictor residual_embed tok_decoder'.split()}

    def create(self,text,voice,delivery,context=None, *, performance='legacy', intensity='natural'):
        from delivery import validate_spoken_words, situational_direction
        # The model text slot is always literal spoken dialogue, including
        # when this adapter is used directly rather than through voice_scene.
        text=validate_spoken_words(text)
        cfg=self.cfg
        tc=cfg['talker_config']
        if voice not in tc['spk_id']:
            raise ValueError('Unknown named CustomVoice speaker; choose an existing voice')
        speaker=tc['spk_id'][voice]
        instruction=DIRECTION[delivery]
        if performance == 'situational':
            instruction=situational_direction(delivery,context,intensity)
        elif performance != 'legacy':
            raise ValueError('Unknown voice performance profile: '+performance)
        elif context:
            if delivery=='whisper':
                instruction='Whisper in natural American English, very close and breathy, so only your friend can hear.'
            instruction=(context+' '+instruction).strip()
        def embed(ids):
            return self.net['text_embed'].run(None,{'text_ids':np.array([ids],np.int64)})[0]
        def encode(s):return self.bpe.encode(s).ids
        def codec(ids):
            return self.net['codec_embed'].run(None,{'codec_ids':np.array([ids],np.int64)})[0]
        start,end=cfg['im_start_token_id'],cfg['im_end_token_id']
        bos,eos,pad=np.split(embed([cfg['tts_'+k+'_token_id'] for k in ['bos','eos','pad']]),3,axis=1)
        pieces=[]
        if instruction:
            pieces.append(embed([start]+encode('user\n'+instruction)+[end]+encode('\n')))
        pieces.append(embed([start]+encode('assistant\n')))
        # Align role, language and speaker with the text and codec streams.
        header=[tc['codec_think_id'],tc['codec_think_bos_id'],tc['codec_language_id']['english'],
                tc['codec_think_eos_id'],speaker,tc['codec_pad_id']]
        pieces.append(codec(header)+np.concatenate([pad]*5+[bos],axis=1))
        pieces.append(np.concatenate([embed(encode(text)),eos],axis=1)+codec([tc['codec_pad_id']]))
        pieces.append(pad+codec([tc['codec_bos_id']]))
        current=np.concatenate(pieces,axis=1)
        talk=self.net['talker_cache']
        state={i.name:np.empty((1,8,0,128),np.float32) for i in talk.get_inputs()[3:]}
        frames=[]
        rng=np.random.default_rng(312)
        def sample(scores):
            ids=np.argpartition(scores,-50)[-50:]
            probs=np.exp((scores[ids]-scores[ids].max()).astype(float)/.9)
            return rng.choice(ids,p=probs/probs.sum())
        pos=0
        stop=tc['codec_eos_token_id']
        for step in range(150):
            last=pos+current.shape[1]
            positions=np.tile(np.arange(pos,last,dtype=np.int64),(3,1,1))
            scores,h,*past=talk.run(None,dict(state,inputs_embeds=current,position_ids=positions,
                                               attention_mask=np.ones((1,last),np.int64)))
            state=dict(zip(state,past))
            pos=last
            logits=scores[0,-1].copy()
            logits[2048:]=-np.inf
            if step>=3:logits[stop]=scores[0,-1,stop]
            for old in {f[0] for f in frames}:
                logits[old]*=1.05 if logits[old]<0 else 1/1.05
            first=sample(logits)
            if first==stop:break
            group=np.zeros((1,16),np.int64)
            group[0,0]=first
            for k in range(1,16):
                prediction=self.net['code_predictor'].run(None,dict(talker_hidden=h[:,-1],codec_ids=group))[0]
                group[0,k]=sample(prediction[0,k-1])
            frames.append(group[0])
            current=pad+self.net['residual_embed'].run(None,dict(codec_ids=group))[0][:,None]
        else:raise RuntimeError('No speech end token within 12 seconds')
        # Decode overlapping windows, keeping each generated frame exactly once.
        # Leave legacy waveform behavior alone so old approved cuts can be
        # reproduced. The situational test route does not wrap earlier codes
        # into unused right context on the first or last decoder invocation.
        chunks=[]
        for i in range(0,len(frames),20):
            a=max(0,i-5)
            end=min(i+20,len(frames))
            if performance=='situational':
                block=np.asarray(frames[a:a+25],dtype=np.int64)
                inputs=np.pad(block,((0,25-len(block)),(0,0)),mode='edge')[None]
            else:
                inputs=np.resize(np.asarray(frames[a:end]),(1,25,16))
            wav=self.net['tok_decoder'].run(None,dict(audio_codes=inputs))[0].ravel()
            if performance=='situational' and (wav.size!=25*1920 or not np.isfinite(wav).all()):
                raise RuntimeError('Invalid voice codec block; no incomplete line was accepted')
            chunks.append(wav[(i-a)*1920:(end-a)*1920])
        return np.concatenate(chunks),24000

