"""The Encore watch: one of the phone's other shells. Its outlines, its print and paint, and where each of its few
drawings is shown. The units and the axis are model.py's, and the screen stands where the open phone's does,
so every page, tap and swipe carries over.

The idea is Marouanbou's (issues 81 to 83): the talking box in place of the phone, with the same screens inside,
a speaker and no keys on its face, a grey strap with a row of holes, and a rise like checking the time. The
drawing is Encore's own."""
import math
import numpy as np
from PIL import Image, ImageDraw
from decals import DPI, canvas, spray, vkit
from mesh import *
from mesh import _patch
from model import ID, LCD

ZLCD=3.05                           # the screen's depth: drawn one to one there
PUSH=[-150,-96]                     # Up and Down, on the right edge
SPK=(0,12)
SCREWS=[(-48,33.5),(48,33.5)]
PLATE=(0,-223.5)
EYE=np.array([85.6,-15.0,-6.0])     # the charm's ring

HOLE=8.0                            # the strap's holes, square

# The drawings: how far back it tips, the turn and the lean, in degrees. Each is used at more than one height.
PICS={'rest':(0,0,0),'turn1':(24,-2,.6),'turn2':(47,-5,1.6),'turn3':(66,-8,2.6)}
# Where: the drawing, and the axis' height from the picture's top. The names are the phone's (dk_phone_geom.h).
SHOW={'rise0':('rest',580),'rise1':('rest',532),'rise2':('rest',500),'rise3':('rest',512),'peek':('rest',510),
      'flip0':('turn3',386),'flip1':('turn3',284),'flip2':('turn2',290),'flip3':('turn1',294),
      'flip4':('rest',288),'flip5':('rest',294),'flip6':('rest',300),'rest':('rest',298),
      'shut0':('rest',301),'shut1':('turn1',303),'shut2':('turn2',304),'shut3':('turn3',302),
      'shut4':('turn3',356),'shut5':('turn3',420)}

def outline():
    """Square shoulders with a step down to the strap, and a guard for the side buttons."""
    R=[(0,-236),(56,-236),(60,-232),(62,-226),(70,-223),(79,-212),(81,-196),(81,-180),(86,-172),(86,-74),(81,-66),
       (81,8),(78,20),(69,30),(62,33),(60,38),(56,42),(0,42)]
    P=resample(np.array(R+[(-min(x,81),y) for x,y in R[::-1]][1:-1],float),420)
    for _ in range(5): P=(np.roll(P,1,0)+2*P+np.roll(P,-1,0))/4
    return resample(P,360)

def swing(pic):
    """What a drawing's turn is worth to the charm."""
    return 1.25*PICS[pic][0]

def turned(name,pics=PICS):
    pitch,yaw,roll=np.radians(pics[name])
    return rotz(roll)@roty(yaw)@rotx(pitch)

def band(m,i,w,th,path,n,holes=()):
    """A strap: a flat band w wide (a number for each point) along points y, z, with holes so far along it."""
    P=np.array(path,float); d=np.r_[0,np.cumsum(np.hypot(*np.diff(P,axis=0).T))]; s=np.linspace(0,d[-1],n)
    y=np.interp(s,d,P[:,0]); z=np.interp(s,d,P[:,1]); W=np.interp(s,d,np.array(w,float))
    for _ in range(3): y[1:-1]=(y[:-2]+2*y[1:-1]+y[2:])/4; z[1:-1]=(z[:-2]+2*z[1:-1]+z[2:])/4
    ty=np.gradient(y); tz=np.gradient(z); L=np.hypot(ty,tz); ny,nz=-tz/L,ty/L
    if nz.mean()<0: ny,nz=-ny,-nz
    R=[]
    for k in range(n):
        o=rrect(W[k],th,min(th/2,2.2),0,0,72); R.append(np.c_[o[:,0],y[k]+ny[k]*o[:,1],z[k]+nz[k]*o[:,1]])
    V,N,T=_patch(R)
    if ((V-np.repeat(np.c_[0*y,y,z],72,0))*N).sum()<0: N=-N
    m.add(V,N,T,i)
    at=np.r_[0,np.cumsum(np.hypot(np.diff(y),np.diff(z)))]
    for h in holes:
        q=np.linspace(h-HOLE/2,h+HOLE/2,4)
        band(m,ID['whole'],[HOLE]*4,th+.7,np.c_[np.interp(q,at,y),np.interp(q,at,z)],4)

def build(press=()):
    """The mesh. press: the keys held down: the speaker lights for L and R, a side button for U and D."""
    m=Mesh(); O=outline()
    # the strap: down off the picture, and up over the wrist and round behind
    band(m,ID['wstrap'],[108,108,106,103,100,98,96,96],8,[(28,-12),(44,-8),(62,-9),(80,-18),(92,-36),(97,-62),(97,-130),(93,-230)],90,[25+k*32 for k in range(8)])
    band(m,ID['wstrap'],[104,104,103,101,99,97,95],8,[(-214,-13),(-238,-13),(-254,-22),(-264,-38),(-265,-58),(-254,-76),(-226,-90)],56,[37])
    slab(m,ID['wback'],inset(O,3),-24,-12,rf=0,rb=6)
    slab(m,ID['wcase'],O,-17,0,rf=4,rb=8,cb=3,step=9)
    front(m,19,(58,14,3,*PLATE),(-41,-222.5))
    # the speaker
    sx,sy=SPK
    slab(m,ID['wspk'],superell(33,17,3.0,sx,sy),-1,.9,rf=.8,capb=False)
    for r,ww in((-1.5,38),(-.5,50),(.5,50),(1.5,38)):
        slab(m,ID['wslotlit' if set('LR')&set(press) else 'wslot'],rrect(ww,3.3,1.6,sx,sy+r*6.9,70),-1,1.3,rf=.2,capb=False)
    sides(m,press,SCREWS)
    return m

def front(m,r,plate,led):
    """What the watch and the radio both have: a raised frame with corners of r, a black surround, the glass and
    the screen, and over them the name's plate and the light."""
    slab(m,ID['wring'],rrect(158,203,r,0,-110,240),-1,2.6,rf=2.2,capb=False)
    B=rrect(149,194,r-4,0,-110,240)
    slab(m,ID['wbezel'],B,-1,2.8,rf=.3,capb=False)
    slab(m,ID['wglass'],inset(B,3.4),-1,3.0,rf=.3,capb=False)
    x,y,w,h=LCD
    m.add(np.array([[x,y,ZLCD],[x+w,y,ZLCD],[x+w,y+h,ZLCD],[x,y+h,ZLCD]],float),np.tile([0,0,1.],(4,1)),np.array([[0,1,2],[0,2,3]]),ID['lcd'])
    slab(m,ID['wplate'],rrect(*plate,120),-1,1.6,rf=1.0,capb=False)
    slab(m,ID['wled'],superell(4.6,2.4,2.6,*led),-1,1.8,rf=1.0,capb=False)

def sides(m,press,screws):
    """And the screws, the buttons on the right edge and the charm's ring."""
    for x,y in screws: slab(m,ID['wscrew'],superell(4.0,4.0,2,x,y,40),-1,1.4,rf=.8,capb=False)
    for k,y in enumerate(PUSH):
        lathe_x(m,ID['wneck'],[(80,.1),(80,5.4),(88,5.4),(88,.1)],y,-9)
        lathe_x(m,ID['wpushlit' if 'UD'[k] in press else 'wpush'],[(87,.1),(87,8.6),(88,9.6),(91.4,9.6),(92.4,8.8),(93,7),(93,.004)],y,-9)
    slab(m,ID['wlug'],rrect(14,6.4,2.4,EYE[0]-8.6,EYE[1],60),-12,-3.6,rf=1.2,rb=1.2)
    torus(m,ID['wring2'],*EYE,3.5,1.15)

def print_on(cover,lit=None,screws=SCREWS,plate=PLATE,keys=()):
    """The name, the paint and the arrows of the side buttons and any keys, as decals.make gives them."""
    from shade import COVERS
    shell=COVERS[cover]['shell'][1]; INK=(12,12,18); D=DPI; out=[]
    w,h=200,340; ox,oy=-100,-268
    S=lambda x,y:((x-ox)*D,(y-oy)*D)
    im=canvas(w,h); d=ImageDraw.Draw(im)
    for (x,y),s in zip(keys,(-1,1)): d.polygon([S(x+s*5.4,y),S(x-s*2.8,y-4.8),S(x-s*2.8,y+4.8)],fill=INK)
    for x,y in screws:
        a=.6+x*.1; d.line([S(x-3.4*math.cos(a),y-3.4*math.sin(a)),S(x+3.4*math.cos(a),y+3.4*math.sin(a))],fill=INK,width=int(1.3*D))
    vkit(im,'ENCORE',plate[0]-.4,plate[1]-4.4,8.8,INK,.2,.22,'m',ox,oy)
    out.append((['wkey','wpushlit','wscrew','wplate'] if keys else ['wscrew','wplate'],np.array(im),ox,oy,D,False))
    # one pass of a can over the shoulder; then which way each side button goes, on the rim beside it
    im=Image.fromarray(spray(w,h,[(-6,92),(16,64),(40,44),(84,28),(112,10)],12,9,drips=((10,74,40,1.7),(30,52,16,1.5),(66,40,14,1.4)),mist=420,edge=1.2))
    d=ImageDraw.Draw(im)
    for k,y in enumerate(PUSH):
        s=-1 if k==0 else 1; on=lit==k
        d.polygon([S(82.6,y+s*4.6),S(79.7,y-s*2.6),S(85.5,y-s*2.6)],
                  fill=(255,190,0) if on else tuple(int(v*.42) for v in shell) if sum(shell)>300 else (168,172,188))
    out.append((['wcase','wring'],np.array(im),ox,oy,D,False))
    return out
