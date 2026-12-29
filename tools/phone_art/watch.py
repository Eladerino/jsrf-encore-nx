"""The Encore watch: the phone's other shell. Its outlines, its print and paint, and where each of its few
drawings is shown. The units and the axis are model.py's, and the screen stands where the open phone's does,
so every page, tap and swipe carries over.

The idea is Marouanbou's (issue 82): the talking box in place of the phone, with the same screens inside. The
drawing is Encore's own."""
import math
import numpy as np
from PIL import Image, ImageDraw
from decals import DPI, canvas, spray, vkit
from mesh import *
from mesh import _patch
from model import ID, LCD

ZLCD=3.05                           # the screen's depth: drawn one to one there
KEYS=[(-50,12),(50,12)]             # Left and Right, under their captions
PUSH=[-150,-96]                     # Up and Down, on the right edge
SPK=(0,12)
SCREWS=[(-48,33.5),(48,33.5)]
PLATE=(0,-223.5)
EYE=np.array([85.6,-15.0,-6.0])     # the charm's ring

# The drawings: the turn and the lean, in degrees. Each is used at more than one height.
PICS={'rest':(0,0),'turn1':(-15,2.5),'turn2':(-28,5),'turn3':(-41,8)}
# Where: the drawing, and the axis' height from the picture's top. The names are the phone's (dk_phone_geom.h).
SHOW={'rise0':('rest',580),'rise1':('rest',532),'rise2':('rest',500),'rise3':('rest',512),'peek':('rest',510),
      'flip0':('turn3',440),'flip1':('turn3',386),'flip2':('turn2',340),'flip3':('turn1',306),
      'flip4':('rest',288),'flip5':('rest',294),'flip6':('rest',300),'rest':('rest',298),
      'shut0':('rest',301),'shut1':('turn1',312),'shut2':('turn2',336),'shut3':('turn3',374),
      'shut4':('turn3',424),'shut5':('turn3',496)}

def outline():
    """Square shoulders with a step down to the strap, and a guard for the side buttons."""
    R=[(0,-236),(56,-236),(60,-232),(62,-226),(70,-223),(79,-212),(81,-196),(81,-180),(86,-172),(86,-74),(81,-66),
       (81,8),(78,20),(69,30),(62,33),(60,38),(56,42),(0,42)]
    P=resample(np.array(R+[(-min(x,81),y) for x,y in R[::-1]][1:-1],float),420)
    for _ in range(5): P=(np.roll(P,1,0)+2*P+np.roll(P,-1,0))/4
    return resample(P,360)

def band(m,i,w,th,path,n):
    """A strap: a flat band w wide (a number for each point) along points y, z."""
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

def build(press=()):
    """The mesh. press: the keys held down, L and R go in, U and D light."""
    m=Mesh(); O=outline()
    # the strap: down off the picture, and up over the wrist and round behind
    band(m,ID['wstrap'],[108,108,104,100,98],8,[(28,-12),(44,-8),(70,-10),(110,-20),(150,-40)],40)
    band(m,ID['wstrap'],[104,104,103,101,99,97,95],8,[(-214,-13),(-238,-13),(-254,-22),(-264,-38),(-265,-58),(-254,-76),(-226,-90)],56)
    slab(m,ID['wback'],inset(O,3),-24,-12,rf=0,rb=6)
    slab(m,ID['wcase'],O,-17,0,rf=4,rb=8,cb=3,step=9)
    # a raised frame, a black surround, the glass and the screen
    slab(m,ID['wring'],rrect(158,203,19,0,-110,240),-1,2.6,rf=2.2,capb=False)
    B=rrect(149,194,15,0,-110,240)
    slab(m,ID['wbezel'],B,-1,2.8,rf=.3,capb=False)
    slab(m,ID['wglass'],inset(B,3.4),-1,3.0,rf=.3,capb=False)
    x,y,w,h=LCD
    m.add(np.array([[x,y,ZLCD],[x+w,y,ZLCD],[x+w,y+h,ZLCD],[x,y+h,ZLCD]],float),np.tile([0,0,1.],(4,1)),np.array([[0,1,2],[0,2,3]]),ID['lcd'])
    slab(m,ID['wplate'],rrect(58,14,3,*PLATE,120),-1,1.6,rf=1.0,capb=False)
    slab(m,ID['wled'],superell(4.6,2.4,2.6,-41,-222.5),-1,1.8,rf=1.0,capb=False)
    # the speaker
    sx,sy=SPK
    slab(m,ID['wspk'],superell(24,14.5,3.2,sx,sy),-1,.9,rf=.8,capb=False)
    for r,ww in((-1,28),(0,34),(1,28)): slab(m,ID['wslot'],rrect(ww,3.4,1.7,sx,sy+r*7.4,70),-1,1.3,rf=.2,capb=False)
    for k,(x,y) in enumerate(KEYS): slab(m,ID['wkey'],superell(17,9.4,2.8,x,y),-1,4.4-(2.0 if 'LR'[k] in press else 0),rf=2.6,cf=1.2,capb=False)
    for x,y in SCREWS: slab(m,ID['wscrew'],superell(4.0,4.0,2,x,y,40),-1,1.4,rf=.8,capb=False)
    for k,y in enumerate(PUSH):
        lathe_x(m,ID['wneck'],[(80,.1),(80,5.4),(88,5.4),(88,.1)],y,-9)
        lathe_x(m,ID['wpushlit' if 'UD'[k] in press else 'wpush'],[(87,.1),(87,8.6),(88,9.6),(91.4,9.6),(92.4,8.8),(93,7),(93,.004)],y,-9)
    slab(m,ID['wlug'],rrect(14,6.4,2.4,EYE[0]-8.6,EYE[1],60),-12,-3.6,rf=1.2,rb=1.2)
    torus(m,ID['wring2'],*EYE,3.5,1.15)
    return m

def print_on(cover,lit=None):
    """The arrows, the name, the paint and the strap's grooves, as decals.make gives them."""
    from shade import COVERS
    shell=COVERS[cover]['shell'][1]; INK=(12,12,18); D=DPI; out=[]
    w,h=200,340; ox,oy=-100,-268
    S=lambda x,y:((x-ox)*D,(y-oy)*D)
    im=canvas(w,h); d=ImageDraw.Draw(im)
    for (x,y),s in zip(KEYS,(-1,1)): d.polygon([S(x+s*5.4,y),S(x-s*2.8,y-4.8),S(x-s*2.8,y+4.8)],fill=INK)
    for x,y in SCREWS:
        a=.6+x*.1; d.line([S(x-3.4*math.cos(a),y-3.4*math.sin(a)),S(x+3.4*math.cos(a),y+3.4*math.sin(a))],fill=INK,width=int(1.3*D))
    vkit(im,'ENCORE',PLATE[0]-.4,PLATE[1]-4.4,8.8,INK,.2,.22,'m',ox,oy)
    out.append((['wkey','wscrew','wplate'],np.array(im),ox,oy,D,False))
    # one pass of a can over the shoulder; then which way each side button goes, on the rim beside it
    im=Image.fromarray(spray(w,h,[(-6,92),(16,64),(40,44),(84,28),(112,10)],12,9,drips=((10,74,40,1.7),(30,52,16,1.5),(66,40,14,1.4)),mist=420,edge=1.2))
    d=ImageDraw.Draw(im)
    for k,y in enumerate(PUSH):
        s=-1 if k==0 else 1; on=lit==k
        d.polygon([S(82.6,y+s*4.6),S(79.7,y-s*2.6),S(85.5,y-s*2.6)],
                  fill=(255,190,0) if on else tuple(int(v*.42) for v in shell) if sum(shell)>300 else (168,172,188))
    out.append((['wcase','wring'],np.array(im),ox,oy,D,False))
    im=canvas(w,h); d=ImageDraw.Draw(im)
    line,groove={'deck':(INK,(150,80,0)),'cyan':((22,160,210),(120,126,146))}.get(cover,((250,200,30),(8,8,12)))
    for y in(-257,-251,-245,49,55.5,62): d.rounded_rectangle([*S(-30,y-1.3),*S(30,y+1.3)],int(1.3*D),fill=groove)
    for s in(-1,1): d.line([S(s*41,-268),S(s*41,72)],fill=line,width=int(2.6*D))
    out.append((['wstrap'],np.array(im),ox,oy,D,None))
    return out
