"""Private close-up mesh. Units measured against front elevation of supplied cast sheet.
Y up, Z forward. Bone 0 torso, 1 skull, intermediate weights on neck only.
"""
from math import sin, cos, pi
import numpy as np

def build():
    tris=[]
    def tri(a,b,c,material,color,bone):
        for p in (a,b,c):
            tris.append((*p[:3],*(p[3:5] if len(p)>3 else (p[0],p[1])),material,*color,
                         bone if bone>=0 else min(1,max(0,(p[1]+57)/28))))
    def strip(a,b,m,col,bone=1,loop=True):
        for i in range(0 if loop else 1,len(a)):
            tri(a[i-1],a[i],b[i],m,col,bone)
            tri(a[i-1],b[i],b[i-1],m,col,bone)
    def loft(rings,m,col,bone=1):
        for a,b in zip(rings,rings[1:]):
            strip(a,b,m,col,bone)
    def body(rows,col,bone=0,m=0,n=24):
        loft([[(w*sin(t),y,z+d*cos(t)) for t in np.arange(n)*(2*pi/n)] for y,w,d,z in rows],m,col,bone)

    skin=(.86,.605,.391)
    # Sculpt from centerline out to temple. The nose and eye sockets share cheek topology.
    rows=[
      (43,18,[15,15,14,14,11,8,4,0,-4]),
      (32,29,[28,28,27,26,24,21,16,10,-3]),
      (17,32,[34,34,34,33,31,28,23,15,-3]),
      (8,33,[35,35,35,34,32,29,24,16,-3]),
      (4,33,[36,35,33,32,30,28,23,16,-3]),
      (0,33,[37,34,33,34,32,28,24,15,-3]),
      (-5,33,[39,34,32,32,31,29,25,15,-4]),
      (-10,32,[43,36,34,33,32,28,23,14,-5]),
      (-16,31,[47,39,35,33,30,26,21,12,-5]),
      (-19,30.5,[40,39,36,33,30,26,20,11,-6]),
      (-21,30,[36,36,35,33,30,26,20,11,-6]),
      (-27,29,[37,37,36,34,30,26,19,11,-6]),
      (-31,28.5,[37,37,36,34,30,25,18,10,-5]),
      (-35,28,[36,36,35,33,29,24,17,10,-4]),
      (-39,26,[38,38,37,34,30,24,18,12,6]),
      (-45,19,[39,39,38,36,33,30,27,24,20]),
      (-49,11,[39,39,38,37,34,33,31,30,26]),
      (-50,9,[36,36,36,35,35,34,32,31,30])]
    rings=[]
    for y,w,z in rows:
        front=[(w*x,y,d) for x,d in zip([0,.12,.24,.4,.55,.7,.83,.95,1],z)]
        back=[(w*cos(t),y,z[-1]-1.24*w*sin(t)) for t in np.arange(1,12)*pi/12]
        rings.append(front+back+[(-x,y,d) for x,y,d in front[:0:-1]])
    # Raise mandibular angle toward ear, leaving flat chin and lip line intact.
    rings=[[(x,y+min(1,max(0,(-y-23)/19))*max(0,30-z)*.26,z) for x,y,z in row] for row in rings]
    loft(rings,1,skin)
    for i,p in enumerate(rings[-1]):tri(p,rings[-1][i-1],(0,-50,29),0,(.51,.305,.18),1)
    body([(-29,23,20,0),(-48,22,21,-3),(-72,24,23,-3),(-84,30,27,0)],(.73,.46,.29),-1)
    # ears, nested rims
    for s in [-1,1]:
        ear=[]
        for scale,d in [(1,0),(.82,3),(.62,2),(.45,0),(.02,-1)]:
            ear.append([(s*(35+scale*6*cos(t)+1.1*sin(t)+d*.6),-11+scale*12*sin(t),
                         -3-scale*6*cos(t)+d) for t in np.arange(12)*pi/6])
        for j in range(4):
            strip(ear[j],ear[j+1],0,np.array(skin)*[.88,1,.69,.51][j])

    # Swept polygon locks, local strand UV down each shaft.
    hair=(.128,.106,.106)
    def lock(path,shade=1,axis=(1,0,0)):
        rings=[]
        pts=np.array(path,float)
        for i,(x,y,z,w,h) in enumerate(pts):
            t=pts[min(i+1,len(pts)-1),:3]-pts[max(i-1,0),:3]
            t/=np.linalg.norm(t)
            v=np.cross(t,axis)
            v/=np.linalg.norm(v)
            u=np.cross(v,t)
            rings.append([(*((x,y,z)+w*cos(a)*u+h*sin(a)*v),j,i) for j,a in enumerate(np.arange(9)*pi/4)])
        for a,b in zip(rings,rings[1:]):
            strip(a,b,2,np.array(hair)*shade,loop=False)
    body([(48,3,5,-3),(44,29,28,-6),(28,36,38,-7),(10,35,31,-14),(-24,27,15,-24),(-38,18,9,-22)],hair,1,2)
    for side in (-1,1):
        def sweep(path,shade):
            lock([(side*x,y,z,w,h) for x,y,z,w,h in path],shade)
        sweep([(23,22,21,6,7),(27,21,13,8,11),(32,18,-10,7,11),(31,17,-35,4,7)],.85)
        # Interleave broad swept wedges with shorter secondary tips.
        for j,(y,z,x) in enumerate([(48,-51,35),(37,-58,36),(25,-56,37),(12,-59,35),(2,-55,32),(-6,-51,29)]):
            sweep([(24,24-j*4,21-j*4,4,5),(30,31-j*7,6-j*2,9,9),
                   (32-j*.65,35-j*8,-18,9,10),(x-3,y-3,-39,6,6),
                   (x,y,z,.08,.08)],.91-j*.025)
        for j in range(4):
            sweep([(1+j*6,20+j*1.7,35-j*1.7,.25,.2),(5+j*6,33,30-j*1.55,8,6),
                   (10+j*6,43-j,10,11,10),(11+j*7,46-j,-16,10,9),
                   (11+j*8,54-j*2,-40-j*2,.1,.1)],1.02-j*.025)
        sweep([(24,31,24,7,8),(27,21,21,7,8),(29,14,17,7,7),(32,-10,10,.3,.3)],.86)
        sweep([(22,33,30,2.2,2),(21,24,34,1.8,2),(20,13,35,.95,1.1),(20,4,35,.15,.2)],1.15)
    lock([(0,21,34,.3,.2),(0,32,31,8,7),(0,44,6,12,10),(0,53,-44,.2,.2)])
    # Structured jacket and shirt collar with separately folded lapels.
    blue=(.162,.19,.349)
    ivory=(.95,.92,.89)
    red=(.519,.092,.156)
    body([(-66,27,24,-3),(-75,52,28,-3),(-87,91,32,-3),(-100,104,37,-4),
          (-135,102,43,-5),(-200,91,42,-4)],blue,0,3)
    body([(-64,24,24,0),(-76,22,27,0),(-100,18,34,0),(-129,6,39,0)],(.76,.73,.71),0,3)
    body([(-67,9,5,28),(-78,10,6,30),(-90,6,5,32),(-116,12,5,36),(-146,5,3,40),(-153,1,1,39)],red,0,3,8)
    for s in [-1,1]:
        def panel(points,c):
            a=[(s*x,y,z) for x,y,z in points]
            for j in range(2,len(a)):tri(a[0],a[j-1],a[j],3,c,0)
        panel([(6,-68,34),(23,-57,9),(27,-74,23),(16,-94,37)],ivory)
        panel([(24,-58,12),(51,-88,28),(34,-86,33),(16,-115,40)],(.21,.244,.43))
        panel([(34,-86,32),(51,-88,27),(37,-91,33)],(.09,.12,.21))
        panel([(34,-86,33),(48,-96,33),(-5,-166,49),(14,-114,41)],(.185,.224,.411))
        panel([(76,-86,9),(95,-87,-7),(125,-160,9),(88,-147,22)],blue)
    tri((-5,-166,49),(5,-166,49),(0,-153,48),3,blue,0)
    for r,z,col in [(5.5,35,(.72,.39,.08)),(4.6,36,(1,.73,.23)),(3.5,37,(.86,.52,.12)),(2.2,38,(1,.79,.32))]:
        for i in range(12):
            tri((36,-100,z+.5),*((36+r*cos(t),-100+r*sin(t),z) for t in (i*pi/6,(i+1)*pi/6)),0,col,0)
    for i in range(8):
        a=i*pi/4
        tri((36,-100,39),*((36+3.95*cos(t),-100+3.95*sin(t),39) for t in (a-.18,a+.18)),0,(.81,.43,.12),0)
    # Smooth only shared surface vertices, preserving hard seams across materials.
    data=np.array(tris,'f')
    xyz=data[:,:3].reshape(-1,3,3)
    normal=np.cross(xyz[:,1]-xyz[:,0],xyz[:,2]-xyz[:,0])
    normal/=np.maximum(1e-7,np.linalg.norm(normal,axis=1,keepdims=True))
    keys,ids=np.unique(data[:,[0,1,2,5]],axis=0,return_inverse=True)
    shared=np.zeros((len(keys),3),'f')
    np.add.at(shared,ids.ravel(),normal.repeat(3,axis=0))
    shared/=np.maximum(1e-7,np.linalg.norm(shared,axis=1,keepdims=True))
    return np.hstack([data,shared[ids.ravel()]])
