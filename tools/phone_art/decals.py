"""Printing and paint on the shell, drawn as pictures at DPI pixels per phone pixel."""
import math, os
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from letters import strokes, rnd
DPI=12
YT,YM,YB=(255,230,70),(250,200,30),(246,172,0)
def canvas(w,h): return Image.new('RGBA',(int(w*DPI),int(h*DPI)),(0,0,0,0))
def vkit(im,s,x,y,size,c,lean=.2,tk=.21,anchor='m',ox=0,oy=0):
    """the kit's lettering as vectors; x,y in phone px (centre-left by anchor), top at y"""
    d=ImageDraw.Draw(im); u=size/6
    adv=lambda ch:(0+2.2 if ch in 'I:.!' else 3.8 if ch=='1' else 4 if ch==' ' else 6)
    w=sum(adv(c_) for c_ in s)*u-2*u
    if anchor=='m': x-=w/2
    elif anchor=='e': x-=w
    t=size*tk
    for ch in s:
        st,_=strokes(ch)
        for pl in st or []:
            pts=[((x+a*u+(6-b)*u*lean-ox)*DPI,(y+b*u-oy)*DPI) for a,b in pl]
            if len(pts)>1: d.line(pts,fill=c,width=max(1,int(t*DPI)),joint='curve')
            for p in pts:
                r=t*DPI/2; d.regular_polygon((p[0],p[1],r*1.06),8,rotation=22.5,fill=c)
        x+=adv(ch)*u
    return w
FONT=os.path.join(os.path.dirname(os.path.abspath(__file__)),'font','mplus1p-bold-keys.ttf')
def spray(w,h,pts,r,seed=3,col=(YT,YM,YB),drips=(),mist=260,edge=.9):
    """a pass of a can along pts (phone px): body with ragged edge, mist falling off, drips. RGBA array"""
    im=Image.new('L',(int(w*DPI),int(h*DPI)),0); d=ImageDraw.Draw(im)
    P=[]
    for (a,b),(e,f) in zip(pts,pts[1:]):
        n=int(math.hypot(e-a,f-b)/.7)
        P+=[(a+(e-a)*k/n,b+(f-b)*k/n) for k in range(n)]
    P.append(pts[-1]); N=len(P)
    for i,(x,y) in enumerate(P):
        rr=r*(1+.10*math.sin(i*.11+seed))+edge*(rnd(i//2,seed)-.5)*2
        q=min(1,(N-1-i)/ (r*.9)); rr*=.35+.65*q
        d.ellipse([(x-rr)*DPI,(y-rr)*DPI,(x+rr)*DPI,(y+rr)*DPI],fill=255)
    M0=np.array(im)>0
    for (x,y,l,t) in drips:
        # a drip grows out of the stroke: wide shoulders where it leaves the paint's edge, a neck, a full round end
        col_=np.nonzero(M0[:,int(np.clip(x*DPI,0,M0.shape[1]-1))])[0]
        if not len(col_): continue
        y0=col_[-1]/DPI-1.2; y1=max(y+l,y0+7)
        for k in range(int((y1-y0)*4)):
            v=k/4; g=v/(y1-y0); rr=t*(.55+3.2*math.exp(-v/1.7)+.22*max(0,(g-.6)/.4)**2)
            d.ellipse([(x-rr)*DPI,(y0+v-rr*.6)*DPI,(x+rr)*DPI,(y0+v+rr*.6)*DPI],fill=255)
        rr=t*.72; d.ellipse([(x-rr)*DPI,(y1-rr)*DPI,(x+rr)*DPI,(y1+rr*1.15)*DPI],fill=255)
    for k in range(mist):
        i=int(rnd(k,seed+1)*(N-1)); x,y=P[i]; a=rnd(k,seed+2)*6.283; q=r*(1.02+ .75*rnd(k,seed+3)**2.2); s=(.22+.5*rnd(k,seed+4)**3)
        X,Y=x+math.cos(a)*q,y+math.sin(a)*q; d.ellipse([(X-s)*DPI,(Y-s)*DPI,(X+s)*DPI,(Y+s)*DPI],fill=255)
    A=np.array(im); H_,W_=A.shape; yy=np.arange(H_)[:,None]/DPI
    # cel steps across the band, measured from its own centre line
    cx=np.array([p[0] for p in P]); cy=np.array([p[1] for p in P]); o=np.argsort(cx); mid=np.interp(np.arange(W_)/DPI,cx[o],cy[o])[None]
    f=(yy-mid)/r
    rgb=np.where((f<-.15)[...,None],col[0],np.where((f<.5)[...,None],col[1],col[2]))
    return np.dstack([rgb,A]).astype(np.uint8)
def make(cover,painted=True,lit=None):
    from shade import COVERS
    import model as P
    c=COVERS[cover]; L=c['leg']; K=c['kana']; out=[]; INK=(12,12,18)
    # --- keypad face, base space
    w,h=168,236; ox,oy=-84,0; im=canvas(w,h); d=ImageDraw.Draw(im); D=DPI
    S=lambda x,y:((x-ox)*D,(y-oy)*D)
    labs=['1','2','3','4','5','6','7','8','9','*','0','#']; kn='あかさたなはまやら゛わ '
    f=ImageFont.truetype(FONT,int(5.6*D))
    for (x,y),t,k in zip(P.NUM,labs,kn):
        vkit(im,t,x-7.5,y-4.0,8,L,.12,.2,'m',ox,oy)
        if k.strip(): d.text(S(x+7.6,y+.4),k,font=f,fill=K,anchor='mm')
    # soft keys: which way they point
    for (x,y),s in zip(P.SOFT,(-1,1)):
        d.polygon([S(x+s*5,y),S(x-s*2.6,y-4.4),S(x-s*2.6,y+4.4)],fill=INK)
    # call / end: the same receiver, lifted and laid flat
    def receiver(x,y,col,ang):
        ca,sa=math.cos(ang),math.sin(ang); R=lambda u,v:S(x+u*ca-v*sa,y+u*sa+v*ca)
        top=[R(8.6*math.cos(t),3.4+6.4*math.sin(t)) for t in np.linspace(math.pi*1.04,math.pi*1.96,24)]
        bot=[R(5.0*math.cos(t),3.2+3.0*math.sin(t)) for t in np.linspace(math.pi*1.96,math.pi*1.04,24)]
        d.polygon(top+bot,fill=col)
        for q in(-1,1): d.polygon([R(q*6.9+a_,b_) for a_,b_ in((-2.4,.4),(2.0,.4),(2.0,4.2),(-2.4,4.2))],fill=col)
    receiver(*P.SIDE[0],(28,148,84),-.62); receiver(*P.SIDE[1],(214,30,38),0)
    # small row: tape, clear, manner
    x,y=P.PILL[0]; d.rounded_rectangle([*S(x-5,y-3),*S(x+5,y+3)],int(.8*D),outline=L,width=int(.9*D)); 
    for s in(-1,1): d.ellipse([*S(x+s*2.3-1.1,y-1.1),*S(x+s*2.3+1.1,y+1.1)],fill=L)
    vkit(im,'CLR',P.PILL[1][0],P.PILL[1][1]-2.2,4.6,L,.12,.2,'m',ox,oy)
    x,y=P.PILL[2]; d.polygon([S(x,y-3.4),S(x+3.4,y+2),S(x-3.4,y+2)],fill=L); d.ellipse([*S(x-1,y+1.6),*S(x+1,y+3.4)],fill=L)
    # reel: three slots in the ring, four direction ticks, hub spokes
    rx,ry=P.RING
    for k in range(3):
        a=-math.pi/2+1.047+k*2.094; d.line([S(rx+math.cos(a)*q,ry+math.sin(a)*q) for q in(15.2,16.8)],fill=(168,170,182),width=int(3.4*D))
    for k in range(4):
        a=k*math.pi/2; X,Y=rx+math.cos(a)*18.6,ry+math.sin(a)*18.6; tx,ty=math.cos(a),math.sin(a)
        d.polygon([S(X+tx*1.7,Y+ty*1.7),S(X-ty*2.5-tx*1.1,Y+tx*2.5-ty*1.1),S(X+ty*2.5-tx*1.1,Y-tx*2.5-ty*1.1)],fill=(246,172,0) if lit==k else INK)
    for k in range(6):   # a cassette hub's six teeth
        a=k*math.pi/3+math.pi/6; d.line([S(rx+math.cos(a)*6.6,ry+math.sin(a)*6.6),S(rx+math.cos(a)*11,ry+math.sin(a)*11)],fill=INK,width=int(2.1*D))
    keys=np.array(im)
    out.append((['key_num','key_soft','key_side','key_pill','ring','hub'],keys,ox,oy,DPI,False))
    if painted and cover=='silver':
        # the broadcast box's base across the foot of the keypad half:
        # a dark block, and the speaker grille in it as rows of slots,
        # each slot lit along its lower edge
        a=canvas(w,h); d=ImageDraw.Draw(a)
        d.rectangle([*S(-84,186),*S(84,226)],fill=(16,16,22,255))
        for r in range(3):
            y=197+r*9
            x=-66
            while x<64:
                d.rounded_rectangle([*S(x,y-1.6),*S(x+12,y+1.6)],int(1.6*D),fill=(4,4,6,255))
                d.line([S(x+1,y+2.4),S(x+11,y+2.4)],fill=(150,154,164,255),width=int(.8*D))
                x+=18
        out.append((['base','basetop','bump','mic'],np.array(a),ox,oy,DPI,False))
    elif painted:
        # paint across the foot of the keypad half
        a=spray(w,h,[(-6,196),(50,204),(110,196),(176,176)],12,5,drips=((62,208,17,1.6),(118,200,14,1.8),(30,204,11,1.3)))
        out.append((['base','basetop','bump','mic'],a,ox,oy,DPI,False))
    # --- lid front: maker's line and the paint on its shoulder
    w,h=168,236; ox,oy=-84,-230; im=canvas(w,h)
    if painted and cover!='silver':
        a=spray(w,h,[(96,-6),(128,8),(150,30),(172,62)],11.5,9,drips=((141,26,22,1.5),(154,46,20,1.7),(127,12,13,1.2)),mist=300)
        out.append((['lid','antcol','bump'],a,ox,oy,DPI,False)); out.append((['lidpanel'],a*np.array([1,1,1,1],np.uint8),ox,oy,DPI,False))
    # maker's name: Encore's yellow label, wrapped round the middle knuckle
    im=canvas(80,20); d=ImageDraw.Draw(im); X=lambda x,y:((x+40)*D,(y+10)*D)
    d.rectangle([*X(-27,-10),*X(27,10)],fill=YM); d.rectangle([*X(-27,-10),*X(27,-1.5)],fill=YT); d.rectangle([*X(-27,4.6),*X(27,10)],fill=YB)
    vkit(im,'ENCORE',-.7,-3.9,7.8,INK,.2,.23,'m',-40,-10)
    out.append((['hinge_l'],np.array(im),-40,-10,DPI,False))
    # --- lid back (seen closed): sprayed name. y runs up from the hinge, so the picture is flipped
    w,h=168,236; ox,oy=-84,-230; im0=np.zeros((h*D,w*D,4),np.uint8)
    if painted and cover!='silver': im0=spray(w,h,[(-8,176),(50,166),(110,150),(178,122)],24,13,drips=((44,186,24,1.9),(88,174,33,2.2),(132,160,18,1.7),(150,150,26,1.5)),mist=520,edge=1.3)
    im=Image.fromarray(im0); t=canvas(w,h)
    if cover=='silver':
        # Professor K's broadcast box on the lid's back. A screenshot
        # from the game itself (Dec 27) caught what Marouanbou meant: not a
        # wristwatch, but the little silver unit K speaks through,
        # a framed screen with a speaker grille at its base. So the
        # lid wears that box: a chunky plate centred on the outer
        # display, the display framed as its screen, the grille
        # slatted beneath it. The display's middle in this picture
        # is (84, 67); the display itself runs x 38..130, y 54..80.
        d=ImageDraw.Draw(t)
        R=lambda x0,y0,x1,y1,r,f: d.rounded_rectangle([(x0*D,y0*D),(x1*D,y1*D)],int(r*D),fill=f)
        R(19,21,149,133,11,(12,12,18,255))       # the plate's inked edge
        R(21,23,147,131,10,(178,182,192,255))    # the silver body
        R(21,23,147,38,9,(240,242,246,255))      # its stepped top lip
        d.line([(25*D,40.5*D),(143*D,40.5*D)],fill=(104,108,118,255),width=int(1.2*D))
        R(29,45,139,89,6,(12,12,18,255))         # the screen's frame
        R(32,48,136,86,4,(240,242,246,255))      # its raised silver rim
        R(35,51,133,83,3,(16,16,22,255))         # the gasket round the glass
        for r in range(4):                       # the grille at its base
            y=99+r*7.5
            d.rounded_rectangle([(57*D,(y-1.7)*D),(111*D,(y+1.7)*D)],int(1.7*D),fill=(10,10,14,255))
            d.line([(59*D,(y+2.6)*D),(109*D,(y+2.6)*D)],fill=(240,242,246,255),width=int(.8*D))
        for sx in (30,138):                      # a screw head at each low corner
            d.ellipse([((sx-3)*D,119.5*D),((sx+3)*D,125.5*D)],fill=(104,108,118,255))
            d.line([((sx-2)*D,122.5*D),((sx+2)*D,122.5*D)],fill=(12,12,18,255),width=int(1.1*D))
        im.alpha_composite(t)
        out.append((['lid'],np.array(im)[::-1],ox,oy-0,DPI,True))
        return out
    vkit(t,'ENCORE',80,140,23,INK,.2,.23,'m',0,0)
    t=t.rotate(12.5,center=(84*D,155*D),resample=Image.BICUBIC); im.alpha_composite(t)
    out.append((['lid'],np.array(im)[::-1],ox,oy-0,DPI,True))
    return out
