"""The Encore radio: a box with an antenna, the phone's third shell. As watch.py has it: the same units, axis and
screen, the same few drawings, each shown at several heights. It has more of its own weight under the screen, two
keys and a round-holed speaker, and it comes up standing, turning to face you.

Marouanbou asked to keep it beside the watch (issue 83). The drawing is Encore's own."""
import watch
from mesh import *
from model import ID
from watch import EYE, ZLCD

KEYS=[(-47,6),(47,6)]               # Left and Right, under their captions
SCREWS=[(-71,36),(71,36)]
PLATE=(0,-220.5)

PICS={'rest':(0,0,0),'turn1':(0,-15,2.5),'turn2':(0,-28,5),'turn3':(0,-41,8)}
SHOW={'rise0':('rest',580),'rise1':('rest',532),'rise2':('rest',500),'rise3':('rest',512),'peek':('rest',510),
      'flip0':('turn3',440),'flip1':('turn3',386),'flip2':('turn2',340),'flip3':('turn1',306),
      'flip4':('rest',288),'flip5':('rest',294),'flip6':('rest',300),'rest':('rest',298),
      'shut0':('rest',301),'shut1':('turn1',312),'shut2':('turn2',336),'shut3':('turn3',374),
      'shut4':('turn3',424),'shut5':('turn3',496)}

def swing(pic): return -2*PICS[pic][1]

def outline():
    """A box with its corners cut, a guard for the side buttons, and a foot past the picture's edge."""
    R=[(0,-230),(64,-230),(83,-211),(83,-180),(86,-174),(86,-72),(83,-66),(83,110),(0,110)]
    P=resample(np.array(R+[(-min(x,83),y) for x,y in R[::-1]][1:-1],float),420)
    for _ in range(3): P=(np.roll(P,1,0)+2*P+np.roll(P,-1,0))/4
    return resample(P,360)

def build(press=()):
    """The mesh. press: the keys held down: it lights, and L and R go in."""
    m=Mesh(); ax,az=58,-10
    lathe_y(m,ID['antcol'],[(-224,.1),(-224,8.6),(-235,8.6),(-238,7.6),(-238,.1)],ax,az)
    lathe_y(m,ID['ant'],[(-238,.1),(-238,5.6),(-256,5.0),(-262,4.6),(-265,3.2),(-266,.004)],ax,az)
    for y in(-244,-248): lathe_y(m,ID['antrib'],[(y,.1),(y,6.4),(y-2,6.4),(y-2,.1)],ax,az)
    slab(m,ID['wcase'],outline(),-17,0,rf=4,rb=8,cb=3,step=9)
    watch.front(m,13,(58,13,2.5,*PLATE),(-43,-220.5))
    slab(m,ID['wspk'],rrect(118,64,5,0,63,160),-1,.9,rf=.8,capb=False)
    for r in range(5):
        for c in range(11): slab(m,ID['wslot'],superell(3.2,3.2,2,(c-5)*10,40+r*9.6,30),-1,1.3,rf=.2,capb=False)
    for (x,y),k in zip(KEYS,'LR'): slab(m,ID['wpushlit' if k in press else 'wkey'],rrect(42,17,3.4,x,y,100),-1,4.4-(2.0 if k in press else 0),rf=2.6,cf=1.2,capb=False)
    watch.sides(m,press,SCREWS)
    return m

def print_on(cover,lit=None):
    return watch.print_on(cover,lit,SCREWS,PLATE,KEYS)
