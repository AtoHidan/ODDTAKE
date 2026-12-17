"""World-space blocking. Units in metres. Y up, +Z towards audience."""
import math
from math import sin,cos,exp
def s(x):
    x=min(1,max(x,0));return x*x*(3-2*x)
def frame(t,a):
    def ramp(l,r):return s((t-l)/(r-l))
    def hold(l,r,d=.28):return ramp(l,l+d)-ramp(r,r+d)
    def hit(u,w=.17):return exp(-((t-u)/w)**2)
    def bounce(u):
        x=max(0,t-u)
        return sin(11*x)*exp(-3*x)
    # Push in, singles, insert, reveal, punch line.
    eye=(.4*sin(t*.65),1.90,6.8-.41*ramp(0,3));look=(0,1.54,0)
    if 3.09<=t<4.54:eye=(-.44,2.3,4.35);look=(1.09,2.03,0)
    elif 4.54<=t<6.34:eye=(.57,2.1,4.40);look=(-1.04,1.95,0)
    elif 6.34<=t<8.10:eye=(-.22,1.95,4.03-.55*ramp(6.34,8.05));look=(1.08,1.72,0)
    elif 8.10<=t<9.08:eye=(.82,2.2,3.3-.4*ramp(8.1,9));look=(-.05,1.06,.55)
    elif 9.08<=t<10.42:eye=(-.65+.61*ramp(9,10.42),1.5,5.6+.84*ramp(9,10.42));look=(0,1.59,0)
    elif 10.42<=t<11.99:eye=(.25,1.72,4.82+.27*ramp(10.42,11.9));look=(.90,1.72,0)
    elif 11.99<=t<14.4:eye=(.19,2,6.53+.54*ramp(12,14));look=(.14,1.73,0)
    elif 14.4<=t:eye=(.74,2.11,4.08-.6*ramp(14.4,17.6));look=(1.17,1.94,0)
    press=hold(8.67,8.89,.075)
    pose=[];faces=[];moods=[];hands=[]
    for k in range(7):
        talk=a[k]
        pop=0.
        if k==0:
            x=-1.17+.23*hold(8.05,8.98)-.26*hold(10.32,14.3)
            y=1.92+.07*sin(t*3)+.12*hit(.59)+.12*hit(5.62)-.21*hold(8.23,8.87,.19)+.21*bounce(10.4)
            z=.04;size=1
            yaw=.42+.25*hold(2.87,4.45)+.21*hold(6.36,8.22)-.26*hold(8,9.01)
            roll=.09*sin(4*t)+.21*hit(5.35,.43)-.23*hit(7.45,.62)+.2*bounce(10.4)
            pitch=.11*hit(2.03)+.29*hold(8,9.65)+.14*hit(5.97)
            smile=.85-1.36*hold(6.7,10.85)
            squint=.75*hit(7.44,.36)
            gesture=hold(.36,2.48)+.8*hold(4.72,5.9)
            hand=(-.58+.21*gesture+.54*hold(8.1,8.92,.33),1.37+.4*gesture+.042*sin(t*4.3)*(1-hold(8.02,9.25))+.53*hit(8.45,.19)-.11*press+.35*bounce(8.89),.52)
            if 8.6<t<8.91:hand=(hand[0],1.36+.53*hit(8.45,.19)*(1-ramp(8.60,8.67))-.1*press+.35*bounce(8.89),.55)
        elif k==1:
            x=1.19+.15*hold(10.23,13.9)+.07*sin(t*2.8)
            y=1.84+.05*sin(t*3+.6)+.18*hit(3.49,.39)-.23*hold(6.39,8.8)+.24*hold(10.3,13.8)+.23*bounce(10.38)+.24*bounce(11.52)
            z=0;size=1.04
            yaw=-.48+.19*hold(6.44,8.9)-.15*hold(9.2,11.4)+.81*hold(12,12.84)+.48*hold(14.21,16.85)+.17*sin(t*10)*hold(12.8,14.1)
            roll=-.06*sin(t*3)+.28*hit(3.78,.41)-.16*hit(7.21,.44)+.29*bounce(10.34)-.12*hit(15.55,.53)
            pitch=.26*hold(6.49,8.8)+.25*hold(9.5,12.12)+.07*sin(t*8)*hold(12.12,14.4)-.05*hold(14.4,17.4)+.19*hit(17.25)
            smile=-.6+.97*hold(.1,2.87)-.35*hold(6.36,10.35)
            squint=.3*hit(3.8,.39)+.6*hold(14.52,16.87)
            hand=(x-.59+.16*hold(6.37,9.11)-.33*hit(3.72,.59),y-.61+.30*hit(3.72,.59)+.24*hold(10.3,13.65),.38)
        else:
            birth,x,y,z=[(10.51,.56,1.38,.87),(11.8,-.27,1.71,.55),(12.35,2.16,1.46,.7),(12.59,.24,2.52,.18),(12.84,2.24,2.55,.14)][k-2]
            pop=ramp(birth,birth+.34)
            x=x*pop+.065*sin(3*t+k)
            y=.99+(y-.99)*pop+.08*sin(t*4+k)+.37*bounce(birth+.16)
            if k==2:
                x-=.32*hold(13.65,16.6,.39)
                y+=.28*hit(17.15,.28)-.11*hold(13.71,16.66,.29)
            if k==3:x-=.38*ramp(13.47,14.27)
            if k==5:x-=.15*ramp(13.78,14.36)
            size=.44*pop
            yaw=.29 if k in (2,3,5) else -.45
            pitch=-.18+.08*sin(t*5+k)
            roll=.22*sin(5*t+k)+.58*bounce(birth)
            smile=1;squint=0;hand=(0,0,0)
        blink=max([hit(b+.05*k,.061) for b in [1.36,3.02,4.34,6.28,7.67,8.94,10.34,12.24,14.41,16.31]])
        pose.append((x,y,z,size));faces.append((yaw,roll,pitch+.04*talk,talk))
        moods.append((smile,(1-blink)*(1-squint),float(k==1)*hold(10.33,14.2),.14*sin(t*4+k)))
        if k<2:hands.append(hand)
    return eye,look,pose,faces,moods,hands,press
