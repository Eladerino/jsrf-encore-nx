"""Shapes and a small software renderer for the Encore phone: triangles go to buffers of
part, normal and place on the part, and ink() finds the lines between them. One unit is
one phone pixel, 1/360 of the picture's height."""
import numpy as np, numba as nb

@nb.njit(cache=True, fastmath=True)
def raster(P, N, L, T, I, W, H, zb, ib, nb_, lb):
    for t in range(T.shape[0]):
        a,b,c = T[t,0],T[t,1],T[t,2]
        x0,y0,x1,y1,x2,y2 = P[a,0],P[a,1],P[b,0],P[b,1],P[c,0],P[c,1]
        ar=(x1-x0)*(y2-y0)-(y1-y0)*(x2-x0)
        if abs(ar)<1e-9: continue
        mx=max(0,int(np.floor(min(x0,x1,x2)))); Mx=min(W-1,int(np.ceil(max(x0,x1,x2))))
        my=max(0,int(np.floor(min(y0,y1,y2)))); My=min(H-1,int(np.ceil(max(y0,y1,y2))))
        ia=1.0/ar
        for y in range(my,My+1):
            py=y+.5
            for x in range(mx,Mx+1):
                px=x+.5
                w0=((x1-px)*(y2-py)-(y1-py)*(x2-px))*ia
                w1=((x2-px)*(y0-py)-(y2-py)*(x0-px))*ia
                w2=1-w0-w1
                if w0<-1e-7 or w1<-1e-7 or w2<-1e-7: continue
                # P[:,2] = 1/w style depth (linear in screen space); larger = nearer
                q=w0*P[a,2]+w1*P[b,2]+w2*P[c,2]
                if q>zb[y,x]:
                    zb[y,x]=q; ib[y,x]=I[t]
                    v0=w0*P[a,2]/q; v1=w1*P[b,2]/q; v2=w2*P[c,2]/q
                    for k in range(3):
                        nb_[y,x,k]=v0*N[a,k]+v1*N[b,k]+v2*N[c,k]
                        lb[y,x,k]=v0*L[a,k]+v1*L[b,k]+v2*L[c,k]

@nb.njit(cache=True, parallel=True)
def ink(ib, zb, nbuf, grp, rad_out, rad_in, crease):
    """0..1 line mask. Outer silhouette gets rad_out, inner part borders rad_in (pixels)."""
    H,W=ib.shape
    e=np.zeros((H,W),np.uint8)
    for y in nb.prange(1,H-1):
        for x in range(1,W-1):
            a=ib[y,x]
            for (dy,dx) in ((0,1),(1,0)):
                b=ib[y+dy,x+dx]
                if (a<0)!=(b<0): e[y,x]=2; break
                if a<0: continue
                ga=grp[a]; gb=grp[b]
                za=1/zb[y,x]; z2=1/zb[y+dy,x+dx]
                if abs(za-z2)>9.0: e[y,x]=max(e[y,x],2)
                elif ga!=gb:
                    if ga>=0 and gb>=0: e[y,x]=max(e[y,x],1)
                elif crease<1:
                    d=0.0
                    for k in range(3): d+=nbuf[y,x,k]*nbuf[y+dy,x+dx,k]
                    if d<crease: e[y,x]=max(e[y,x],1)
    m=np.zeros((H,W),np.bool_)
    R=int(np.ceil(max(rad_out,rad_in)))
    for y in nb.prange(H):
        for x in range(W):
            hit=False
            for dy in range(-R,R+1):
                yy=y+dy
                if yy<0 or yy>=H: continue
                for dx in range(-R,R+1):
                    xx=x+dx
                    if xx<0 or xx>=W: continue
                    v=e[yy,xx]
                    if v==0: continue
                    r=rad_out if v==2 else rad_in
                    if dx*dx+dy*dy<=r*r: hit=True; break
                if hit: break
            m[y,x]=hit
    return m

# ---------- outlines ----------
def bez(p0,p1,p2,p3,n):
    t=np.linspace(0,1,n,endpoint=False)[:,None]
    p0,p1,p2,p3=map(np.array,(p0,p1,p2,p3))
    return (1-t)**3*p0+3*(1-t)**2*t*p1+3*(1-t)*t*t*p2+t**3*p3

def resample(p,n):
    q=np.vstack([p,p[:1]]); d=np.r_[0,np.cumsum(np.hypot(*np.diff(q,axis=0).T))]
    s=np.linspace(0,d[-1],n,endpoint=False)
    return np.c_[np.interp(s,d,q[:,0]),np.interp(s,d,q[:,1])]

def half(path,n=260):
    """path: right half from top centre to bottom centre as [('C',p1,p2,p3) | ('L',p)] after a start point; mirrored."""
    cur=path[0]; out=[]
    for seg in path[1:]:
        if seg[0]=='C': out.append(bez(cur,seg[1],seg[2],seg[3],40)); cur=seg[3]
        else: out.append(bez(cur,np.array(cur)*2/3+np.array(seg[1])/3,np.array(cur)/3+np.array(seg[1])*2/3,seg[1],20)); cur=seg[1]
    r=np.vstack(out+[np.array([cur])])
    l=r[1:-1][::-1]*[-1,1]
    return resample(np.vstack([r,l]),n)

def rrect(w,h,r,cx=0,cy=0,n=120,sq=1.0):
    w/=2;h/=2;r=min(r,w,h); a=np.linspace(0,np.pi/2,16)
    pts=[]
    for sx,sy,o in ((1,-1,-np.pi/2),(1,1,0),(-1,1,np.pi/2),(-1,-1,np.pi)):
        pts.append(np.c_[sx*(w-r)+r*np.cos(a+o),sy*(h-r)+r*np.sin(a+o)])
    return resample(np.vstack(pts),n)+[cx,cy]

def superell(a,b,e,cx=0,cy=0,n=120):
    t=np.linspace(0,2*np.pi,n*4,endpoint=False)
    c,s=np.cos(t),np.sin(t)
    return resample(np.c_[a*np.sign(c)*abs(c)**(2/e),b*np.sign(s)*abs(s)**(2/e)],n)+[cx,cy]

def inset(p,d):
    if abs(d)<1e-9: return p.copy()
    t=np.roll(p,-1,0)-np.roll(p,1,0); t/=np.hypot(*t.T)[:,None]
    n=np.c_[-t[:,1],t[:,0]]   # inward for clockwise-on-screen order
    # orientation check
    A=np.sum(p[:,0]*np.roll(p[:,1],-1)-np.roll(p[:,0],-1)*p[:,1])
    if A<0: n=-n
    return p+n*d

class Mesh:
    def __init__(s): s.V=[];s.N=[];s.T=[];s.I=[];s.nv=0
    def add(s,V,N,T,i):
        s.V.append(V);s.N.append(N);s.T.append(T+s.nv);s.I.append(np.full(len(T),i,np.int32));s.nv+=len(V)
    def arrays(s): return np.vstack(s.V),np.vstack(s.N),np.vstack(s.T).astype(np.int64),np.concatenate(s.I)

def _patch(rings, close=None):
    """rings: list of (n,3) with matching points -> smooth patch"""
    n=len(rings[0]); V=np.vstack(rings); T=[]
    for k in range(len(rings)-1):
        a=k*n+np.arange(n); b=k*n+(np.arange(n)+1)%n; c=a+n; d=b+n
        T.append(np.c_[a,b,d]); T.append(np.c_[a,d,c])
    T=np.vstack(T)
    fn=np.cross(V[T[:,1]]-V[T[:,0]],V[T[:,2]]-V[T[:,0]])
    N=np.zeros_like(V)
    for k in range(3): np.add.at(N,T[:,k],fn)
    N/=np.maximum(np.linalg.norm(N,axis=1),1e-9)[:,None]
    return V,N,T

def slab(m,i,outl,z0,z1,rf=2.,rb=0.,cf=0.,cb=0.,capb=True,face=None,step=6):
    """Extruded outline from z0 (back) to z1 (front). rf/rb: edge rounding front/back,
    cf/cb: crown height of front/back. face: id for the flat front cap."""
    def ring(d,z): p=inset(outl,d); return np.c_[p,np.full(len(p),z)]
    R=[]
    if rb>0:
        for a in np.linspace(0,np.pi/2,step): R.append(ring(rb*(1-np.sin(a)),z0+rb*(1-np.cos(a))))
    else: R.append(ring(0,z0))
    if rf>0:
        for a in np.linspace(0,np.pi/2,step): R.append(ring(rf*(1-np.cos(a)),z1-rf*(1-np.sin(a))))
    else: R.append(ring(0,z1))
    V,N,T=_patch(R)
    c2=outl.mean(0)
    # outward check
    k=len(outl)//4
    ref=V[(len(R)//2)*len(outl)+k]; 
    out=np.r_[ref[:2]-c2,0]
    if np.dot(N[(len(R)//2)*len(outl)+k],out)<0: N=-N
    m.add(V,N,T,i)
    def cap(base,z,cr,sgn,idc):
        S=[1,.85,.7,.5,.3,.12,.0] if cr else [1,.5,0]
        R=[]
        for q in S:
            p=c2+(base-c2)*q; R.append(np.c_[p,z+sgn*cr*(1-q*q)*np.ones(len(p))])
        V,N,T=_patch(R)
        if not cr: N=np.tile([0,0,float(sgn)],(len(V),1))
        else:
            # smooth dome: normals from the ideal ellipse, so no ridges show in the flat shading
            ab=np.maximum(np.abs(base-c2).max(0),1e-3); e=(V[:,:2]-c2)/ab**2*2*cr
            N=np.c_[e,np.full(len(V),float(sgn))]; N/=np.linalg.norm(N,axis=1)[:,None]
        m.add(V,N,T,idc)
    cap(inset(outl,rf),z1,cf,1,i if face is None else face)
    if capb: cap(inset(outl,rb),z0,cb,-1,i)

def lathe_x(m,i,xr,cy=0,cz=0,n=48):
    """Solid of revolution round an x-parallel axis. xr: list of (x,r)."""
    a=np.linspace(0,2*np.pi,n,endpoint=False)
    R=[np.c_[np.full(n,x),cy+r*np.cos(a),cz+r*np.sin(a)] for x,r in xr]
    V,N,T=_patch(R)
    d=V-[0,cy,cz]; d[:,0]=0
    if (N*d).sum()<0: N=-N
    m.add(V,N,T,i)

def lathe_y(m,i,yr,cx=0,cz=0,n=40):
    a=np.linspace(0,2*np.pi,n,endpoint=False)
    R=[np.c_[cx+r*np.cos(a),np.full(n,y),cz+r*np.sin(a)] for y,r in yr]
    V,N,T=_patch(R)
    d=V-[cx,0,cz]; d[:,1]=0
    if (N*d).sum()<0: N=-N
    m.add(V,N,T,i)

def torus(m,i,cx,cy,cz,R,r,n=48,k=12,flat=1.):
    a=np.linspace(0,2*np.pi,n,endpoint=False); b=np.linspace(0,2*np.pi,k,endpoint=False)
    V=[];N=[]
    for bb in b:
        V.append(np.c_[cx+(R+r*np.cos(bb))*np.cos(a),cy+(R+r*np.cos(bb))*np.sin(a),np.full(n,cz+r*flat*np.sin(bb))])
        N.append(np.c_[np.cos(bb)*np.cos(a),np.cos(bb)*np.sin(a),np.full(n,np.sin(bb))])
    V=np.vstack(V);N=np.vstack(N);T=[]
    for q in range(k):
        q2=(q+1)%k; A=q*n+np.arange(n);B=q*n+(np.arange(n)+1)%n;C=q2*n+np.arange(n);D=q2*n+(np.arange(n)+1)%n
        T+= [np.c_[A,B,D],np.c_[A,D,C]]
    m.add(V,N,np.vstack(T),i)

def ball(m,i,c,r,n=20):
    yr=[(c[1]-r*np.cos(a),max(r*np.sin(a),1e-3)) for a in np.linspace(0,np.pi,n)]
    lathe_y(m,i,yr,c[0],c[2],24)

def rotx(a): c,s=np.cos(a),np.sin(a); return np.array([[1,0,0],[0,c,-s],[0,s,c]])
def roty(a): c,s=np.cos(a),np.sin(a); return np.array([[c,0,s],[0,1,0],[-s,0,c]])
def rotz(a): c,s=np.cos(a),np.sin(a); return np.array([[c,-s,0],[s,c,0],[0,0,1]])
