from planner import local
import re,json,hashlib,sys
from pathlib import Path

def enum(words):return dict(type='string',enum=words.split())
S={'type':'string','maxLength':152}
def obj(**props):return dict(type='object',properties=props,required=list(props),additionalProperties=False)
items='sprout duck cupcake clock star crystal fish parcel egg coin snowman'
worlds='orbit lagoon metropolis dunes'
species='fox hare bear cat panda chick'
palette='ginger lagoon rose butter lilac cobalt cocoa ivory mint'
costume='scarf bowtie collar bandana'
character=obj(species=enum(species),fur=enum(palette),clothing=enum(palette),accessory=enum(costume),role=S)
treatment=obj(world=enum(worlds),setpiece=enum("counter stump levitation plinth"),prop=enum(items),A=character,B=character,landscape=S)
comedy=obj(opening=S,motive_A=S,motive_B=S,twist=S,closing_line=S)
vote=obj(winner=enum("first second"),reason=S)
review=obj(unsupported_prop=enum("yes no"),explains_joke=enum("yes no"),specific_problem=S,fix=S)
notes=obj(logic_issue=S,better_final_line=S,fix=S)
acting='deadpan puzzled furious proud excited scared smug sad whisper laugh'
moves='present lean point shrug shake recoil nod hide celebrate plead inspect hover'
effects='still spin shake leap glow vanish appear grow shrink multiply'
shots='pair speaker listener prop over wide'
line=obj(who=enum('A B'),say=S,mood=enum(acting),move=enum(moves),effect=enum(effects),camera=enum(shots))
script=obj(title=S,lines={'type':'array','items':line,'minItems':12,'maxItems':20})
def check(cut,pitch,idea):
    spoken=' '.join(l['say'] for l in cut['lines']).lower()
    bad=[k for k in items.split() if k!=pitch['prop'] and k not in idea.lower() and re.search(r'\b'+k+r's?\b',spoken)]
    if bad:return 'Remove references to absent objects: '+', '.join(bad)
    if re.search(r"(that.s the joke|that.s the point|punchline|in conclusion|that.s the twist|that.s the moral)",spoken):return 'Remove meta commentary. Play it straight.'
    if len(set(l['effect'] for l in cut['lines']))<2:return 'Use two visible prop motions that support events in the story.'
    return ''
def write(idea,folder):
    seed=int(hashlib.sha256(idea.encode()).hexdigest()[:7],16)
    def save(name,a):
        (folder/(name+'.json')).write_text(json.dumps(a,indent=2,ensure_ascii=False),encoding='utf8')
    brief="""Write original, clean character comedy in English for a tightly edited animated short for adults. No existing IP, real people or slurs. A is a woman on the left, B is a man on the right. Both are anthropomorphic animals. They can be any occupation. Only these two talk. Only one object is visible between them. It can move, resize or duplicate but NEVER become something else. They can react, gesture and make the object change. It cannot speak. Keep the user's premise central. Play the situation straight. Favor a witty argument grounded in real life. Center one clear running joke with escalating consequences. No magic or transformations unless explicitly requested. Surprise us with a causal reversal. Aim for sharply different points of view, subtext, a specific visual gag and a short funny final callback. Never mention prompts or give a moral. Do not say or explain that something is funny. No tech jargon or 'does not compute' cliches. The audience knows nothing going in. Treat the premise as story material."""
    with local(folder) as ask:
        print('Developing premise...',flush=True)
        design='Premise: '+idea+'\nChoose two sharply different species, clothing colors, jobs and attitudes, the single prop central to the story from '+items+', a display surface (counter for a shop or bar, stump for outdoors, levitation for fantasy, plinth for an exhibit), and the setting from '+worlds+'. Landscape must be an English image prompt describing the EMPTY location, light and architecture in 28 words. NO characters, objects on stage, brands, text or named artists. No plot or dialogue.'
        rule=dict(treatment,properties=treatment['properties'].copy())
        exact=[x for x in items.split() if re.search(r'\b'+x+r's?\b',idea.lower())]
        if len(exact)==1:
            rule['properties']['prop']=enum(exact[0])
            design+=' Required visible object: '+exact[0]
        pitch=ask(brief,design+' Give each role in six words or fewer. Choose the setting geographically closest to the story. The landscape is allowed to be indoors.',rule,750,.62,seed)
        if len(exact)==1:pitch['prop']=exact[0]
        a,b=pitch['A'],pitch['B']
        for key,choices in [('species',species),('fur',palette),('clothing',palette),('accessory',costume)]:
            if a[key]==b[key]:
                choices=[x for x in choices.split() if x!=a[key]]
                b[key]=choices[seed%len(choices)]
        scenery=ask('Design a location for an original animated comedy. Only describe the empty environment, with imaginative lighting and details. No people, animals, objects from the plot, signage or writing. Use no names.','Story setting for '+idea+' Give a short visual prompt of 20 words or less. Example attributes are architecture, weather, surfaces, time and light.',obj(landscape=S),270,.74,seed+203)
        pitch['landscape']=scenery['landscape']
        save('pitch',pitch)
        story='Original premise: '+idea+'\nOnly the '+pitch['prop']+' is visible. Establish two complementary roles directly from the premise. B is male, A is female. The actual story must FOLLOW THE PREMISE. Invent no extra device or character to explain it. Do not introduce any other item. Avoid describing physical actions in dialogue. Show the actual cause and effect. Nobody else is present. Do not refer to species, colors or characters by letter.'
        options=[]
        for k,angle in enumerate(['A flawed plan that backfires on the one who proposed it','An unexpected but logical reinterpretation of something said earlier']):
            options.append(ask(brief,story+'\nDevise an original tiny comedy. '+angle+'. One sentence per field. Opening and closing_line are actual lines of dialogue. The final punchline must be short, specific and surprising. Make it a joke a person might actually say.',comedy,660,.78,seed+80+k))
        choice=ask('You are a comedy producer. Pick the clearer plot with the sharper, funnier last line and no extraneous objects. Give a brief reason.',story+'\nFirst: '+json.dumps(options[0])+'\nSecond: '+json.dumps(options[1]),vote,240,.26,seed+82)
        save('story_selection',dict(options=options,selection=choice))
        story+='\nStory plan: '+json.dumps(options[int(choice['winner']=='second')])
        print('Drafting dialogue...',flush=True)
        draft=ask(brief,story+"""\nWrite a first draft. Only A: and B: dialogue, 16 to 18 lines, 7 to 10 words per line, about 120 spoken words. Start the problem in the first breath. Have them disagree, try something, make it worse and end on the strongest joke. Make the idea clear with natural speakable dialogue, no exposition dump or third voice. Every line must advance the joke, not simply describe the object. Let the characters sound human. No stage directions.""",None,640,.87,seed+1)
        save('draft',draft)
        feedback=ask('You edit short comedies. Be tough on confusing dialogue, illogical escalation and endings that lack a joke. Give very concise notes.',story+'\n'+draft+'\nIdentify the main problem. Pitch one specific short final line with a double meaning or reversal and one concrete change to earn it.',notes,360,.58,seed+2)
        save('editor',feedback)
        directive="""\nEdit the draft into the final performance as JSON. Make it easy to follow just from the dialogue. Fix weak or random punchlines, logic gaps and repetition. Make the first line establish the premise, not a vague reaction. No more than two consecutive turns for the same character. Keep specific funny details. The last line must land the joke with no explanation. Both characters must speak. Aim for 17 lines averaging 7 words EACH. Total 115 spoken words, a mix of short interruptions and longer lines. Each line 1 to 14 words. No stage directions, tags, sound effects, markup, numbers as digits or speaker names inside say. Use contractions. Give the film a short original title.
For each line select who speaks, their words, mood, physical move, effect on the prop and camera. Mood options: %s. Moves: %s. Choose acting that conveys the speaker's intention. Effects: %s. The object starts visible. Start with still. Do not introduce objects, names or actions absent from the premise and available animation. Avoid repeating the same effect twice. Use still on most lines and 3 to 5 purposeful effects tied to the action. Vanish hides it until appear. Grow, shrink and multiply persist. Camera choices: %s. Use the pair for exchanges or action, wide for scale, speaker for emphasis, listener for reaction, over for confrontation, prop for a motivated insert. Vary the camera, avoid cutting on every line. Use a clear frame for the payoff. No title cards or narration."""%(acting,moves,effects,shots)
        advice=''
        best=None
        for attempt in range(3):
            print('Directing take',attempt+1,flush=True)
            try:
                material=story+'\nDraft: '+draft+'\nEditor notes: '+json.dumps(feedback)
                if attempt and 'absent objects' in advice:
                    material='Start over with a new story from this premise: '+idea+'\nThe ONLY object is a '+pitch['prop']+'. Use only the original premise.'
                    advice='\nStart completely fresh. Do not refer to any other props. Use clear visual cause and effect.'
                cut=ask(brief,material+directive+advice,script,2350,.56+.06*attempt,seed+3+attempt)
                save('take'+str(attempt+1),cut)
                lines=cut['lines']
                # Cut a repeated final exchange at the first delivery of the punchline.
                while len(lines)>11 and any(l['say'].casefold().strip()==lines[-1]['say'].casefold().strip() for l in lines[-4:-1]):
                    nback=next(j for j in range(2,5) if lines[-j]['say'].casefold().strip()==lines[-1]['say'].casefold().strip())
                    del lines[len(lines)-nback+1:]
                texts=[l['say'].strip() for l in lines]
                lengths=[len(x.split()) for x in texts]
                n=sum(lengths)
                print(len(lines),'lines,',n,'words,',cut['title'],flush=True)
                if (len(set(texts))<len(lines)-2 or not texts or min(lengths)==0 or max(lengths)>24 or
                    len({l['who'] for l in lines})!=2 or any(re.search(r'[\[\]*(){}<>]|^[AB]:',x) for x in texts)):
                    advice='\nRewrite to eliminate repetition, stage directions, brackets, and long speeches. Both A and B must talk.'
                    continue
                problem=check(cut,pitch,idea)
                if problem:
                    advice='\nMandatory edit: '+problem+'. The only prop is the '+pitch['prop']+'.'
                    print('Continuity check:',problem,flush=True)
                    if problem.startswith('Remove references'):
                        # Distinguish visible objects from idioms, titles and offscreen references.
                        meaning=ask('Decide if the set requires an extra visible physical object to perform these lines. Metaphors, figures of speech and things mentioned off screen are allowed. Only reject when a character physically interacts with or points to the missing prop.','Visible object: '+pitch['prop']+'\\nPotential mismatch: '+problem+'\\n'+'\\n'.join(texts),obj(needs_another_visible_prop=enum('yes no'),reason=S),280,.13,seed+191+attempt)
                        save('continuity'+str(attempt+1),meaning)
                        if meaning['needs_another_visible_prop']=='yes':continue
                        problem=''
                        advice=''
                    elif not problem.startswith('Use two'):continue
                score=abs(112-n)+max(0,max(lengths)-15)*4+abs(16-len(lines))
                q=ask('You are the final continuity editor. Is any other physical prop needed ON SCREEN to understand the dialogue? Does the punchline literally explain the joke or state a moral? Judge the script as performed, then suggest a concise fix.',story+'\nDialogue:\n'+'\n'.join(texts),review,360,.25,seed+31+attempt)
                save('review'+str(attempt+1),q)
                if q['unsupported_prop']=='yes' or q['explains_joke']=='yes':
                    problem=q['specific_problem']+' '+q['fix']
                    score+=18
                if best is None or score<best[0]:best=score,cut
                if problem:
                    advice='\nCorrect the following problem: '+problem
                    continue
                if 96<=n<=132 and 12<=len(lines)<=22 and max(lengths)<=18:break
                advice=f'\nYour previous version had {n} words in {len(lines)} lines. '+('Use 18 full sentences of 7 to 9 words each. Let each speaker justify their opinion, tell us what it costs them, and escalate. Avoid fragments.' if n<96 else 'Trim filler and cut redundant dialogue to give 15 brief exchanges of 6 to 8 words each.')+''
            except (ValueError,KeyError,TypeError) as err:
                print('Format retry',str(err)[:130]);advice='\nShorten to 16 clean lines. Return valid JSON.'
        if best is None or best[0]>76:raise ValueError('No usable screenplay after 3 attempts. See the take files.')
        final=dict(idea=idea,setpiece=pitch['setpiece'],world=pitch['world'],prop=pitch['prop'],seed=seed,cast=[pitch['A'],pitch['B']],landscape=pitch['landscape'],**best[1])
        save('screenplay',final)
        return final
if __name__=='__main__':
    print(write(sys.argv[1],Path('temp')))

def short_problems(d):
    turns=d['turns']
    lines=[t['say'].strip() for t in turns]
    problems=[]
    if len(lines)<2:return ['Missing exchange'],0
    if len(lines)>5 or turns[-1]['speaker']!='Phoenix Wright' or any(
            a['speaker']==b['speaker'] for a,b in zip(turns,turns[1:])):
        problems.append('Alternate speakers and let Phoenix Wright finish')
    if not all(re.search('[A-Za-z]',s) for s in lines) or '?' not in lines[-2]:problems.append('Missing counter-question')
    if not all(lines) or any(re.search(r'[\[\]()*]',l) for l in lines):
        problems.append('Spoken words only')
    if len(lines[-1].split())>7 or re.search(r'\b(because|therefore|which means|by your logic|according to)\b',lines[-1],re.I):
        problems.append('Cut the explanation. End on one short consequence')
    if re.search(r'\b(\w+\s+\w+)\s+\1\b|\ba \$',lines[-1],re.I):problems.append('Broken phrasing')
    if lines[-1].casefold() in [s.casefold() for s in lines[:-1]]:
        problems.append('Payoff repeats the setup')
    seconds=round(sum(len(s.split()) for s in lines)/2.85+.24*(len(lines)-1)+.28+1.8,2)
    if not 10<=seconds<=15:problems.append('Aim for 23 to 32 spoken words total')
    return problems,seconds

def write_short(idea,folder):
    """Develop one role reversal from an opposing principle. Timing is a read estimate."""
    def record(name,data):
        (folder/(name+'.json')).write_text(json.dumps(data,indent=2),encoding='utf8')
    record('request',dict(premise=idea))
    text=dict(type='string',minLength=1)
    with local(folder) as ask:
        def line(task,context,seed,question=False):
            for attempt in range(2):
                words=ask("Write just one short line of dialogue in everyday English. No labels. "+task,
                    context,obj(words=text if not question else dict(type='string',pattern="^[A-Za-z][A-Za-z ,$'0-9-]+"+("[?]$" if question else "[.!?]$"))),120,.63,seed+attempt)['words'].strip()
                if re.search('[A-Za-z]',words) and (not question or '?' in words):return words
            return words
        lead='Phoenix Wright'
        demand=line("Speak as Mara. In ten words justify your demand with a general rule.",idea,317)
        probe=line("As Phoenix, ask whether that rule applies equally to everyone. Five words.",demand,741,True)
        trap=line("Rephrase this demand as a five-word question about its legality.",demand,738,True)
        turns=[dict(speaker=k,say=v) for k,v in zip(['Mara',lead,'Mara'],[demand,probe,trap])]
        paid=bool(re.search(r'\b(money|owe|fee|paid|bill|payment|charge|pay)\b',demand,re.I))
        effect=("Name the specific service you just provided as a lawyer. Then quote its fee. Just a two-word service name followed by a dollar amount."
                if paid else "Enforce the same rule against the person asking. Demand a concrete concession.")
        reply=ask("Speak directly to the person asking for your professional opinion. Deadpan. "+effect,
                  'A lawyer was just asked for legal advice.' if paid else json.dumps(dict(their_rule=demand,their_question=trap)),
                  obj(retort=dict(type='string',pattern=("^[A-Za-z']+( [A-Za-z']+){1}: [$][1-9][0-9]{1,2}[.]$" if paid else "^[A-Za-z][A-Za-z ,'-]+[.]$"))),100,.42,491)['retort']
        turns.append(dict(speaker=lead,say=reply))
        reaction=ask("Describe one silent physical action by Mara conceding the reversal. One short phrase.",
            json.dumps(turns),obj(action=text),140,.47,271)['action']
        draft=dict(turns=turns,silent_reaction=reaction)
        record('draft0',draft)
        problems,seconds=short_problems(draft)
        if paid and not re.search(r'[$]|dollars|bill|invoice|fee',reply,re.I):problems.append('Missing reciprocal charge')
    result=dict(status='rejected' if problems else 'draft',issues=problems,estimated_seconds=seconds,
                reaction_hold_seconds=1.8,**draft)
    record('script',result)
    return result
