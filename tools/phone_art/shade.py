"""The covers' colours, the cel shading and the camera."""
import numpy as np
from mesh import raster, ink, rotx, roty, rotz
from model import *
F=1100.0                    # camera distance; the LCD plane is the 1:1 plane
VPY=-110.0                  # vanishing point: middle of the LCD
LIGHT=np.array([-.42,-.62,.66]); LIGHT/=np.linalg.norm(LIGHT)
def C(*c): return np.array(c,float)
# covers: shell (shade, base, light), panel, key faces, legends
COVERS={
 'pearl': dict(shell=[(150,156,178),(214,218,226),(248,248,242)],panel=[(126,132,154),(186,191,204),(222,225,230)],top=[(168,174,192),(226,229,232),(250,250,245)],
               key=[(176,180,196),(240,240,236),(255,255,250)],leg=(34,35,44),kana=(112,118,140),hinge=[(112,118,140),(178,184,200),(236,238,240)],ant=[(120,126,146),(188,193,206),(236,238,240)]),
 'deck':  dict(shell=[(17,17,23),(40,42,53),(74,77,94)],panel=[(12,12,18),(28,29,37),(50,52,64)],top=[(20,20,27),(48,50,62),(82,85,102)],
               key=[(38,40,50),(72,75,92),(108,112,132)],leg=(248,248,242),kana=(160,164,182),hinge=[(24,25,32),(58,61,75),(112,116,136)],ant=[(17,17,23),(40,42,53),(82,85,102)]),
 'spray': dict(shell=[(206,122,0),(250,192,20),(255,232,84)],panel=[(24,24,31),(44,46,57),(74,77,94)],top=[(24,24,31),(48,50,62),(82,85,102)],
               key=[(38,40,50),(72,75,92),(108,112,132)],leg=(248,248,242),kana=(160,164,182),hinge=[(24,25,32),(58,61,75),(112,116,136)],ant=[(24,25,32),(58,61,75),(112,116,136)]),
 'cyan':  dict(shell=[(8,98,150),(22,160,210),(124,226,250)],panel=[(196,202,214),(232,234,236),(250,250,246)],top=[(196,202,214),(236,238,238),(252,252,248)],
               key=[(10,110,162),(30,168,216),(134,230,250)],leg=(12,12,18),kana=(8,72,112),hinge=[(112,118,140),(178,184,200),(236,238,240)],ant=[(120,126,146),(188,193,206),(236,238,240)]),
 # Professor K's broadcast box, as a cover (Dec 27, 2026, Marouanbou's
 # request): silver case, black face and keys, the light gone red.
 'silver': dict(shell=[(104,108,118),(178,182,192),(240,242,246)],panel=[(10,10,14),(24,24,30),(44,46,54)],top=[(16,16,20),(34,35,42),(60,62,72)],
               key=[(26,26,32),(58,60,68),(96,98,108)],leg=(242,242,238),kana=(150,152,162),hinge=[(96,100,110),(170,174,184),(238,240,242)],ant=[(104,108,118),(178,182,192),(240,242,246)]),
}
def mats(cv):
    c=COVERS[cv]; M={}
    dark=[(8,8,12),(14,14,20),(30,31,40)]
    M.update(lid=c['shell'],base=c['shell'],lidpanel=c['panel'],basetop=c['top'],glass=[(10,10,15)]*2+[(22,23,31)],lens=[(10,10,15)]*2+[(26,27,36)],
      earwell=c['panel'],earslot=dark,bump=[(70,74,90),(112,117,136),(168,172,188)],keywell=[tuple(int(v*.55) for v in c['top'][0])]*3,
      key_soft='chrome',lensrim='chrome',key_side=c['key'],key_pill=c['key'],key_num=c['key'],ring=[(196,198,204),(248,248,242),(255,255,255)],hubwell=dark,
      hub=[(10,140,196),(28,182,234),(124,238,255)],hinge_b=c['hinge'],hinge_l=c['hinge'],pin=[(10,130,184),(16,172,226),(124,238,255)],antcol=c['ant'],
      ant=c['ant'],antrib=c['ant'],vol=c['panel'],port=dark,mic=dark,screw=dark,medal='chrome',led=[(16,172,226),(124,238,255),(220,252,255)],
      label=[(246,172,0),(255,230,70),(255,240,140)],cordloop='chrome',cord=[(12,12,18),(34,35,44),(74,77,94)],bead_y=[(226,146,0),(255,214,50),(255,244,170)],
      bead_c=[(10,130,184),(50,196,240),(200,248,255)],charm=[(12,12,18),(34,35,44),(74,77,94)],charmlab=[(246,172,0),(255,226,60),(255,240,140)],charmwin=dark,
      charmreel=[(206,206,204),(248,248,242),(255,255,255)],charmhub=[(16,172,226),(60,208,248),(124,238,255)])
    M.update(canbody=[(214,132,0),(255,206,34),(255,238,120)],canband=[(12,12,18),(34,35,44),(74,77,94)],candome='chrome',cancap=[(10,130,184),(50,196,240),(200,248,255)],
      wheeltyre=[(10,130,184),(40,188,236),(160,240,255)],wheelhub=[(196,198,204),(248,248,242),(255,255,255)],wheelwell=[(12,12,18),(34,35,44),(74,77,94)],wheelbore='chrome',
      lug=c['shell'],eyelet='chrome',rice=[(190,194,206),(248,248,242),(255,255,255)],nori=[(10,18,18),(24,40,38),(52,78,70)],eye=[(12,12,18)]*3)
    if cv=='cyan': M['key_side']=COVERS['pearl']['key']
    if cv=='silver':
        M['led']=[(150,14,14),(214,26,26),(255,110,96)]       # the broadcast light, red
        M['hub']=[(110,114,124),(182,186,196),(242,244,246)]  # the reel's hub in the case's silver
        M['pin']=[(110,114,124),(182,186,196),(242,244,246)]
    # the watch (watch.py)
    steel=[(110,114,124),(182,186,196),(242,244,246)]; s=c['shell']
    M.update(wcase=s,wback=c['hinge'],wring=[s[1],tuple((a+b)/2 for a,b in zip(s[1],s[2])),s[2]],wbezel=[(10,10,14),(24,24,30),(52,54,66)],wglass=M['glass'],
      wplate=[(246,172,0),(250,200,30),(255,230,70)],wled=[(150,14,14),(226,30,30),(255,120,104)],
      wspk=[s[2]]*3 if cv=='deck' else [tuple(int(v*.8) for v in s[0]),s[0],s[1]],wslot=dark,wkey='chrome',wslotlit=[(246,172,0),(255,214,50),(255,244,170)],whole=dark,wscrew='chrome',wneck=dark,
      wpush=steel if cv=='silver' else c['key'],wpushlit=[(246,172,0),(255,214,50),(255,244,170)],wlug=s,wring2='chrome',
      wstrap={'deck':COVERS['spray']['shell'],'cyan':COVERS['pearl']['top']}.get(cv,[(66,68,76),(112,115,124),(158,161,170)]))
    return M
GRP=np.arange(len(NAMES)).astype(np.int64)
for n in('sublcd','lcd'): GRP[ID[n]]=ID['glass' if n=='lcd' else 'lens']
for n in('earslot','mic','keywell','eye','wslot','wslotlit','wneck','whole'): GRP[ID[n]]=-1
GRP[ID['lens']]=ID['lens']
GRP[ID['wglass']]=ID['glass']

def pose(lid,base,strap_m,base_pitch,lid_open,roll=0,yaw=0,pitch=0,off=(0,0,0)):
    """base_pitch: tilt of the keypad half (deg, + brings its foot to the player); lid_open: angle of the lid from
    upright-to-camera (0 = LCD square to the camera, 180-ish = folded down over the keys)."""
    G=rotz(np.radians(roll))@roty(np.radians(yaw))@rotx(np.radians(pitch))
    Rb=G@rotx(np.radians(base_pitch)); Rl=G@rotx(np.radians(-lid_open))
    VV=[];NN=[];LL=[];TT=[];II=[];nv=0
    for m,R in((lid,Rl),(base,Rb),(strap_m,G)):
        if m is None: continue
        V,N,T,I=m.arrays()
        VV.append(V@R.T+np.array(off));NN.append(N@R.T);LL.append(V);TT.append(T+nv);II.append(I);nv+=len(V)
    return np.vstack(VV),np.vstack(NN),np.vstack(LL),np.vstack(TT),np.concatenate(II)

def render(geo,W,H,ox,oy,s,ss=3,decals=None,lcd=None,sub=None,cover='pearl',ink_out=1.05,ink_in=.5,lines=True,zplane=2.05,lcd_on=1.0,persp=True):
    """W,H output size; (ox,oy) output pixel of the hinge axis; s output px per phone px. Returns RGBA float."""
    V,N,L,T,I=geo; W2,H2=W*ss,H*ss; k=s*ss
    f=F/(F-(V[:,2]-zplane)) if persp else np.ones(len(V))
    P=np.c_[(ox*ss)+V[:,0]*f*k,(oy*ss)+(VPY+(V[:,1]-VPY)*f)*k,f/F]
    zb=np.zeros((H2,W2));ib=np.full((H2,W2),-1,np.int32);nb_=np.zeros((H2,W2,3));lb=np.zeros((H2,W2,3))
    raster(P,N,L,T,I,W2,H2,zb,ib,nb_,lb)
    n=nb_/np.maximum(np.linalg.norm(nb_,axis=2),1e-9)[...,None]
    M=mats(cover); col=np.zeros((H2,W2,3)); hit=ib>=0
    nl=n@LIGHT
    # half vector highlight
    hv=LIGHT+np.array([0,0,1.]); hv/=np.linalg.norm(hv); sp=n@hv
    for name,i in ID.items():
        q=ib==i
        if not q.any(): continue
        if name in('lcd','sublcd'): continue
        m=M.get(name,[(255,0,255)]*3)
        if m=='chrome':
            t=-n[q][:,1]*.8-n[q][:,0]*.2
            st=np.array([(60,64,82),(120,126,148),(176,181,196),(226,229,234),(250,250,248),(150,156,176),(255,255,255)],float)
            col[q]=st[np.digitize(t,[-.62,-.40,-.22,.02,.42,.62])]
        else:
            m=np.array(m,float); v=nl[q]
            col[q]=m[np.digitize(v,[.34,.90])]
            if name in('bead_y','bead_c','ant','antcol','hinge_b','hinge_l','led','pin'):
                w=sp[q]>.985; cc=col[q]; cc[w]=(255,255,255); col[q]=cc
    lx,ly=lb[...,0],lb[...,1]
    if decals:
        for ids,img,x0,y0,dpi,back in decals:
            q=np.isin(ib,[ID[a] for a in ids])
            if back is not None: q&=(lb[...,2]<-6) if back else (lb[...,2]>-6)
            u=((lx[q]-x0)*dpi).astype(int); v=((ly[q]-y0)*dpi).astype(int)
            ok=(u>=0)&(v>=0)&(u<img.shape[1])&(v<img.shape[0])
            px=np.zeros((q.sum(),4)); px[ok]=img[v[ok],u[ok]]
            a=px[:,3:]/255; cc=col[q]; shade=np.where(nl[q]<.34,.72,1.)[:,None]
            col[q]=cc*(1-a)+px[:,:3]*shade*a
    if lines:
        mask=ink(ib,zb,n,GRP,ink_out*k/2,ink_in*k/2,-2.)
        col[mask]=(12,12,18); hit=hit|mask
    for name,tex,box in(('lcd',lcd,LCD),('sublcd',sub,SUB)):
        q=ib==ID[name]
        if tex is None or not q.any(): col[q]=(16,16,22); continue
        u=np.clip(np.floor(lx[q]-box[0]+1e-6).astype(int),0,box[2]-1); v=np.clip(np.floor(ly[q]-box[1]+1e-6).astype(int),0,box[3]-1)
        if name=='sublcd': v=box[3]-1-v
        col[q]=tex[v,u,:3]*lcd_on
    rgba=np.dstack([col,hit*255.])
    pm=rgba.copy(); pm[...,:3]*=pm[...,3:]/255
    pm=pm.reshape(H,ss,W,ss,4).mean((1,3))
    return pm      # premultiplied

