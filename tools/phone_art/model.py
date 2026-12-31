"""The Encore phone, modelled. All numbers in phone pixels (1/360 of the screen height).
Hinge axis is the origin. Lid runs up (y<0), base runs down (y>0), z towards the player."""
import numpy as np
from mesh import *
from mesh import _patch

# part ids ---------------------------------------------------------------
NAMES='''lid lidpanel glass lcd bump earwell earslot led label base basetop keywell key_soft key_side ring hub key_pill key_num
hinge_b hinge_l pin antcol ant antrib lidback lens sublcd lensrim cordloop cord bead_y bead_c charm charmlab charmreel charmhub vol screw mic port medal ringlip hubwell charmwin canbody canband candome cancap wheeltyre wheelhub wheelwell wheelbore rice nori eye lug eyelet
wcase wback wring wbezel wglass wplate wled wspk wslot wslotlit wscrew wneck wpush wpushlit wstrap whole wlug wring2 wkey'''.split()   # the last row is the watch's and the radio's (watch.py, radio.py)
ID={n:i for i,n in enumerate(NAMES)}

LCD=(-66,-198,132,176)          # x,y,w,h in lid space: 132 x 176
SUB=(-46,-74,92,26)             # outer display, back of the lid, y counted from the hinge when closed

LID=[(0,-226),('C',(33,-226),(56,-223),(66,-210)),('C',(73,-201),(77,-186),(78.5,-160)),
     ('C',(80.5,-118),(80.5,-76),(78,-38)),('C',(77,-22),(75,-12),(69,-6)),('L',(0,-6))]
BASE=[(0,6),('L',(66,6)),('C',(74,8),(78,20),(79,42)),('C',(80.5,90),(80,140),(76,176)),
      ('C',(72,210),(52,228),(0,229))]
PANEL=[(0,-206),('C',(30,-206),(50,-205.5),(66,-203)),('C',(71,-202),(73,-198),(73.6,-190)),('C',(75.6,-120),(75.6,-70),(73,-26)),
       ('C',(72.4,-18),(69,-15),(62,-14)),('C',(40,-12),(20,-11.4),(0,-11.4))]
GLASS=[(0,-202.4),('L',(64,-202.4)),('C',(69,-202.4),(70,-200),(70.2,-196)),('C',(71.4,-120),(71.4,-70),(70,-24)),
       ('C',(69.6,-19.6),(68,-18.6),(63,-18.4)),('L',(0,-18.0))]

NUM=[(c*45,94+r*23.5) for r in range(4) for c in(-1,0,1)]
SOFT=[(-52,20),(52,20)]
SIDE=[(-52,49),(52,49)]
PILL=[(-45,72),(0,74),(45,72)]
RING=(0,37)

# The charm's eyelet: a chrome ring through a lug moulded on the base's top right corner (base space).
EYE=np.array([82.6,9.6,-6.0]); EYE_R=3.5
CORD=2.3                        # one of the cord's four links
def build(press=()):
    """Two meshes: the lid, which turns, and the base with the hinge's outer knuckles. press: the keys held down."""
    p=press
    lid=Mesh(); base=Mesh()
    L=half(LID,300)
    slab(lid,ID['lid'],L,-17,0,rf=4.5,rb=11,cb=5,step=9,face=ID['lid'])
    # back shell: re-tag happens by z in the shader
    slab(lid,ID['lidpanel'],half(PANEL,260),-1,1.6,rf=1.6,capb=False)
    slab(lid,ID['glass'],half(GLASS,260),-1,2.0,rf=.5,capb=False)
    x,y,w,h=LCD
    q=np.array([[x,y,2.05],[x+w,y,2.05],[x+w,y+h,2.05],[x,y+h,2.05]],float)
    lid.add(q,np.tile([0,0,1.],(4,1)),np.array([[0,1,2],[0,2,3]]),ID['lcd'])
    for s in(-1,1): slab(lid,ID['bump'],superell(6,6,2,s*45,-212.5),-1,2.4,rf=1.6,cf=.6,capb=False)
    slab(lid,ID['earwell'],superell(24,5.6,2.4,0,-214),-1,1.0,rf=.8,capb=False)
    for k in(-2,-1,0,1,2): slab(lid,ID['earslot'],rrect(5,2.2,1.1,k*7,-214,60),-1,1.3,rf=.2,capb=False)
    # antenna: collar moulded into the lid's back, stub above
    ax,az=52,-10
    lathe_y(lid,ID['antcol'],[(-204,.1),(-206,5),(-212,7.8),(-226,8.4),(-229,8),(-229,.1)],ax,az)
    lathe_y(lid,ID['ant'],[(-229,.1),(-229,6.4),(-246,5.6),(-252,5.2),(-255,3.8),(-256.4,.1)],ax,az)
    lathe_y(lid,ID['antrib'],[(-232.4,.1),(-232.4,6.9),(-234.6,6.8),(-234.6,.1)],ax,az)
    # outer display
    cy=SUB[1]+SUB[3]/2
    B=Mesh()
    slab(B,ID['lensrim'],superell(58,24,3.2,0,cy),-1,3.4,rf=2.2,capb=False)
    slab(B,ID['lens'],superell(54,20,3.2,0,cy),-1,4.0,rf=.8,cf=.0,capb=False)
    x,y,w,h=SUB
    q=np.array([[x,y,4.05],[x+w,y,4.05],[x+w,y+h,4.05],[x,y+h,4.05]],float)
    B.add(q,np.tile([0,0,1.],(4,1)),np.array([[0,1,2],[0,2,3]]),ID['sublcd'])
    slab(B,ID['led'],superell(7,2.2,3,0,cy+31),-1,3.2,rf=1.2,capb=False)
    V,N,T,I=B.arrays()
    # B is authored as seen from behind with y up from hinge: turn over to the lid's back
    R=np.diag([1.,1.,-1.]); V=V@R; N=N@R; V[:,2]-=21.0
    lid.add(V,N,T,0); lid.I[-1]=I
    # ---- base
    slab(base,ID['base'],half(BASE,300),-34,0,rf=5,rb=12,cb=2,step=9)
    P=inset(half(BASE,300),7.0); P[:,1]=np.maximum(P[:,1],10.5)
    slab(base,ID['basetop'],P,-1,1.0,rf=1.,capb=False)
    def key(name,o,z=3.2,rf=1.6,cf=.9,down=False,gap=1.5,well=True):
        slab(base,ID[name],o,-1,z-(1.7 if down else 0),rf=rf,cf=cf,capb=False)
    for k,(x,y) in enumerate(SOFT): key('key_soft',superell(16,8.6,2.6,x,y),4.4,3.0,1.6,('L' if k==0 else 'R') in p)
    for k,(x,y) in enumerate(SIDE): key('key_side',superell(16,8.6,2.6,x,y),3.4,2.2,1.0,('C' if k==0 else 'E') in p)
    slab(base,ID['ring'],superell(23,23,2,*RING),-1,4.2,rf=2.4,cf=0,capb=False)
    slab(base,ID['hubwell'],superell(13.4,13.4,2,*RING),-1,4.4,rf=.1,capb=False)
    slab(base,ID['hub'],superell(11.4,11.4,2,*RING),-1,6.0-(1.8 if 'OK' in p else 0),rf=2.4,cf=1.0,capb=False)
    for x,y in PILL: key('key_pill',superell(15.5,6.2,2.8,x,y),3.0,1.6,.6)
    for x,y in NUM: key('key_num',superell(18,8.8,2.7,x,y),3.4,2.0,1.0)
    slab(base,ID['mic'],rrect(7,2,1,0,190,40),-1,1.4,rf=.2,capb=False)
    for s in(-1,1): slab(base,ID['bump'],superell(4.4,4.4,2,s*42,198),-1,2.4,rf=1.4,cf=.5,capb=False)
    for y0,y1 in((28,46),(50,68)):  # volume keys on the left edge
        o=rrect(5,y1-y0,2.4,-79.5,(y0+y1)/2,60); slab(base,ID['vol'],o,-22,-12,rf=2,rb=2)
    slab(base,ID['port'],rrect(34,6,2.4,0,226.5,80),-22,-10,rf=2,rb=2)
    # the lug the charm's ring goes through
    slab(base,ID['lug'],rrect(12,6.4,2.4,EYE[0]-8.6,EYE[1],60),-12,-3.6,rf=1.2,rb=1.2)
    torus(base,ID['eyelet'],EYE[0],EYE[1],EYE[2],EYE_R,1.15)
    # hinge barrel: base owns the outer knuckles, the lid owns the middle one
    r=9.2
    def knuckle(i,a,b,m=base): lathe_x(m,i,[(a,.1),(a,r-1.0),(a+.35,r-.4),(a+1,r),(b-1,r),(b-.35,r-.4),(b,r-1.0),(b,.1)])
    knuckle(ID['hinge_b'],-68,-39); knuckle(ID['hinge_b'],39,68)
    lathe_x(lid,ID['hinge_l'],[(-38,.1),(-38,r-1),(-37.6,r-.4),(-37,r),(37,r),(37.6,r-.4),(38,r-1),(38,.1)])
    for s in(-1,1): lathe_x(base,ID['pin'],[(s*68,.1),(s*68,6.6),(s*71,6.4),(s*72,5.2),(s*72,.1)])
    return lid,base

CHARMS=('cassette','can','wheel','onigiri')
def strap(ang,ang2,twist,at,kind='cassette',link=CORD):
    """A cord from at, two beads and a charm; angles in radians from straight down."""
    m=Mesh(); a0=np.array(at,float)-[0,4,10]
    def along(p,a,l): return p+np.array([np.sin(a)*l,np.cos(a)*l,0])
    p=a0+[0,4,10]; pts=[p]
    n=4
    for k in range(n):
        a=ang+(ang2-ang)*k/(n-1); p=along(p,a,link); pts.append(p)
    pts=np.array(pts)
    for off in(-1.0,1.0):   # doubled cord
        nn=np.c_[np.gradient(pts[:,1]),-np.gradient(pts[:,0]),0*pts[:,0]]; nn/=np.linalg.norm(nn,axis=1)[:,None]
        w=np.sin(np.linspace(0,np.pi,len(pts)))*1.0+.5
        q=pts+nn*off*w[:,None]
        b=np.linspace(0,2*np.pi,8,endpoint=False)
        R=[np.c_[c[0]+.8*np.cos(b)*nn[j,0],c[1]+.8*np.cos(b)*nn[j,1],c[2]+.8*np.sin(b)] for j,c in enumerate(q)]
        V,N,T=tube(R,q); m.add(V,N,T,ID['cord'])
    e=pts[-1]; ball(m,ID['bead_y'],along(e,ang2,2.6),3.0); ball(m,ID['bead_c'],along(e,ang2,8.0),2.6)
    c=along(e,ang2,26.5)
    C=Mesh()
    if kind!='cassette': return finish(m,CHARM[kind](C),c,ang2,twist,None)
    slab(C,ID['charm'],rrect(27,18,2.6),-2.6,2.6,rf=1.0,rb=1.0)
    slab(C,ID['charmlab'],rrect(22,5,.8,0,-4.6),2,2.9,rf=.1,capb=False)
    slab(C,ID['charmwin'],rrect(19,7,3.4,0,2.6),2,2.8,rf=.1,capb=False)
    for s in(-1,1):
        slab(C,ID['charmreel'],superell(2.9,2.9,2,s*5.6,2.6,48),2,3.2,rf=.2,capb=False)
        slab(C,ID['charmhub'],superell(1.3,1.3,2,s*5.6,2.6,36),2,3.4,rf=.1,capb=False)
    return finish(m,C,c,ang2,twist,rotz(np.pi/2).T)

def finish(m,C,c,ang2,twist,Q):
    V,N,T,I=C.arrays()
    if Q is not None: V=V@Q; N=N@Q
    R=(rotz(-ang2)@roty(twist)).T
    V=V*1.12@R+c; N=N@R
    m.add(V,N,T,0); m.I[-1]=I
    return m

# Encore's other charms: a spray can, a skate wheel and a rice ball. Each hangs from y -14, as the cassette does.
def can(C):
    lathe_y(C,ID['cancap'],[(-14,.1),(-14,2.6),(-13.4,3.2),(-9.2,3.4),(-9.2,.1)],0,0)
    lathe_y(C,ID['candome'],[(-9.4,.1),(-9.4,4.2),(-8,5.8),(-6.4,7.0),(-5.6,7.7),(-5.0,7.7),(-5.0,.1)],0,0)
    lathe_y(C,ID['canbody'],[(-5.2,.1),(-5.2,7.3),(11.6,7.3),(12.6,6.8),(13.0,5.8),(13.0,.1)],0,0)
    lathe_y(C,ID['canband'],[(-.6,.1),(-.6,7.5),(6.4,7.5),(6.4,.1)],0,0)
    return C
def wheel(C):
    y=-2.9
    slab(C,ID['wheeltyre'],superell(11.2,11.2,2,0,y,90),-4.6,4.6,rf=2.6,rb=3.0)
    slab(C,ID['wheelhub'],superell(7.6,7.6,2,0,y,70),3,5.0,rf=.7,capb=False)
    for k in range(5): slab(C,ID['wheelwell'],superell(1.55,1.55,2,5.1*np.sin(k*np.pi*.4),y-5.1*np.cos(k*np.pi*.4),24),4,5.3,rf=.1,capb=False)
    slab(C,ID['wheelwell'],superell(2.5,2.5,2,0,y,40),4,5.6,rf=.2,capb=False)
    slab(C,ID['wheelbore'],superell(1.2,1.2,2,0,y,30),4,6.0,rf=.3,capb=False)
    return C
def onigiri(C):
    a=np.linspace(0,2*np.pi,150,endpoint=False); r=np.array([1/max(np.cos((t-k)) for k in(np.pi/2,np.pi/2+2*np.pi/3,np.pi/2-2*np.pi/3)) for t in a])
    P=np.c_[np.cos(a)*r,np.sin(a)*r]*7.4
    for _ in range(16): P=(np.roll(P,2,0)+np.roll(P,-2,0)+P)/3          # round the corners
    P[:,0]*=1.12; P[:,1]+=-13.6-P[:,1].min()
    slab(C,ID['rice'],P,-4.4,4.4,rf=2.6,rb=2.6)
    slab(C,ID['nori'],rrect(8.0,7.8,.8,0,P[:,1].max()-3.7,60),-4.9,4.9,rf=.6,rb=.6)
    for s in(-1,1): slab(C,ID['eye'],superell(1.0,1.5,2,s*3.0,-5.4,24),4,4.7,rf=.1,capb=False)
    return C
CHARM=dict(can=can,wheel=wheel,onigiri=onigiri)

def tube(R,q):
    V,N,T=_patch(R); c=np.repeat(q,len(R[0]),0)
    if ((V-c)*N).sum()<0: N=-N
    return V,N,T
