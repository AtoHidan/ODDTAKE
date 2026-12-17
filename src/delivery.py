"""One optional leading cue per line. No synthesis dependencies."""
import re

CUES = frozenset('neutral whisper scream sceptical scared deadpan awkward nervous annoyed relieved excited sincere confused'.split())
ALIASES = {'skeptical':'sceptical', 'dry':'deadpan'}
INTENSITIES = frozenset(('subtle', 'natural', 'strong'))

_DIRECTION = {
    'neutral': 'Everyday conversation. Group the words by thought, with emphasis where the meaning changes.',
    'whisper': 'Actually whisper, quietly and breath-led. Keep consonants clear and phrases connected.',
    'scream': 'Project a real urgent shout with clear words. Keep syllables short rather than sustaining a yell.',
    'sceptical': 'Question the claim with a small lift on the doubtful point; let the rest sound conversational.',
    'scared': 'Let the breath catch briefly before the thought, then speak clearly without a repeated stutter.',
    'deadpan': 'Play it straight and dry, with ordinary phrasing and no extra pause to announce a punchline.',
    'awkward': 'Give the thought one small hesitation where it fits. The rest of the line stays fluid.',
    'nervous': 'Keep the speaker trying to sound composed; show nerves in a brief breath or slight emphasis.',
    'annoyed': 'Let irritation sharpen the key phrase without shouting, clipping words, or stretching the ending.',
    'relieved': 'Release the tension with an easier breath and a warmer emphasis. Keep the words moving.',
    'excited': 'Brighten the thought with a lift on the important words, not loud emphasis on every syllable.',
    'sincere': 'Speak warmly and directly as if to one person. Stay conversational, not ceremonial.',
    'confused': 'Let emphasis reveal which detail does not make sense. Avoid a drawn-out question contour.',
}

def situational_direction(cue, context=None, intensity='natural'):
    if cue not in CUES or intensity not in INTENSITIES:
        raise ValueError('Invalid delivery direction')
    # Intensity shapes emphasis, not playback duration, pitch, speaker
    # selection or an implied quieter/slower second sentence.
    strength = {
        'subtle': 'Keep the emotion understated, with the same normal speed and clear, connected words.',
        'natural': 'Let the intention land in the phrasing, without extra pauses or stretched vowels.',
        'strong': 'Make the intention clear through emphasis; keep words connected and intelligible.',
    }[intensity]
    return ' '.join(filter(None, (
        _DIRECTION[cue], strength, f'Situation: {context}' if context else None,
    )))

def situational_mix_target(cue, intensity='natural'):
    """Different delivery modes keep their relative loudness in the edit."""
    base = {'whisper': .052, 'scream': .14}.get(cue, .105)
    return base * {'subtle': .90, 'natural': 1.0, 'strong': 1.10}[intensity]

def contains_spoken_markup(text):
    """Callers send only spoken words to the audio text slot."""
    return any(s in text for s in ('[', ']', '<|', '|>'))

def validate_spoken_words(text):
    if not isinstance(text, str) or not text.strip() or contains_spoken_markup(text):
        raise ValueError('Provide only spoken words; put acting cues in delivery, not in the transcript')
    return text

def parse(line):
    text = line['say'].strip()
    prefix = re.match(r'^\[([a-zA-Z]+)\]', text)
    if prefix:
        if 'delivery' in line:
            raise ValueError('Use one delivery per line')
        text = text[prefix.end():].strip()
    value = (prefix[1] if prefix else line.get('delivery', 'neutral')).lower()
    cue = ALIASES.get(value, value)
    if cue not in CUES:
        raise ValueError('Invalid acting cue')
    validate_spoken_words(text)
    result=dict(line, say=text, delivery=cue)
    if 'intensity' in line:
        intensity = line['intensity']
        if not isinstance(intensity, str) or intensity not in INTENSITIES:
            raise ValueError('Expected subtle, natural, or strong delivery intensity')
    if 'context' in line:
        scene=line['context']
        if not isinstance(scene,str) or not scene.strip() or any(s in scene for s in ('[',']','<|','|>')):
            raise ValueError('Expected plain scene context')
        result['context']=scene.strip()
    return result

def require_support(line, *, cues, scene_context, intensity=False):
    if line['delivery'] not in cues:
        raise ValueError('Unsupported delivery: '+line['delivery'])
    if 'context' in line and not scene_context:
        raise ValueError('Unsupported scene context')
    if 'intensity' in line and not intensity:
        raise ValueError('Unsupported delivery intensity')

