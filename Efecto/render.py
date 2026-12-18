import json, sys, subprocess, numpy as np
from PIL import Image, ImageDraw, ImageFont
K=3
def col(c): return ((c>>24)&255,(c>>16)&255,(c>>8)&255,(c&255)/255.0)
def render(fx,t,left,W,full,out,bg=(70,90,60)):
    ops=json.loads(subprocess.check_output(['./dump',str(fx),str(t),str(left),str(W),str(full)]))
    w,h=int(W*K),int(448*K)
    yy,xx=np.mgrid[0:h,0:w]
    img=np.zeros((h,w,3),np.float32)
    img[...,0]=bg[0]+40*(yy/h); img[...,1]=bg[1]+50*(yy/h); img[...,2]=bg[2]+60*(yy/h)
    clip=[(0,0,w,h)]
    def cr():
        return clip[-1]
    def blend(mask,rgb,a):
        x0,y0,x1,y1=cr(); m=np.zeros((h,w),bool); m[max(y0,0):min(y1,h),max(x0,0):min(x1,w)]=True; m&=mask
        if np.isscalar(a): a=np.full((h,w),a,np.float32)
        for i in range(3):
            c=rgb[i] if np.ndim(rgb[i])==0 else rgb[i]
            img[...,i]=np.where(m,img[...,i]*(1-a)+c*a,img[...,i])
    def tri(p,cs):
        (x0,y0),(x1,y1),(x2,y2)=p
        mnx,mxx=int(max(min(x0,x1,x2)-1,0)),int(min(max(x0,x1,x2)+2,w)); mny,mxy=int(max(min(y0,y1,y2)-1,0)),int(min(max(y0,y1,y2)+2,h))
        if mxx<=mnx or mxy<=mny: return
        d=(y1-y2)*(x0-x2)+(x2-x1)*(y0-y2)
        if abs(d)<1e-9: return
        gx,gy=np.meshgrid(np.arange(mnx,mxx)+0.5,np.arange(mny,mxy)+0.5)
        l0=((y1-y2)*(gx-x2)+(x2-x1)*(gy-y2))/d; l1=((y2-y0)*(gx-x2)+(x0-x2)*(gy-y2))/d; l2=1-l0-l1
        m=(l0>=-1e-6)&(l1>=-1e-6)&(l2>=-1e-6)
        r=sum(l*c[0] for l,c in zip((l0,l1,l2),cs)); g=sum(l*c[1] for l,c in zip((l0,l1,l2),cs)); b=sum(l*c[2] for l,c in zip((l0,l1,l2),cs)); a=sum(l*c[3] for l,c in zip((l0,l1,l2),cs))
        x0c,y0c,x1c,y1c=cr()
        cm=np.zeros_like(m); cm[max(y0c-mny,0):max(min(y1c,mxy)-mny,0),max(x0c-mnx,0):max(min(x1c,mxx)-mnx,0)]=True; m&=cm
        sub=img[mny:mxy,mnx:mxx]
        for i,c in enumerate((r,g,b)): sub[...,i]=np.where(m,sub[...,i]*(1-a)+c*a,sub[...,i])
    def stroke(pts,c,th,closed=False):
        lay=Image.new('L',(w,h),0); d=ImageDraw.Draw(lay); P=[(x*K,y*K) for x,y in pts]
        if closed: P=P+[P[0]]
        d.line(P,fill=255,width=max(1,int(round(th*K))),joint='curve')
        m=np.array(lay)>0; blend(m,c[:3],c[3])
    texts=[]
    for op in ops:
        k=op[0]
        if k=='poly':
            c=col(op[1]); p=op[2]; pts=[(p[i]*K,p[i+1]*K) for i in range(0,len(p),2)]
            lay=Image.new('L',(w,h),0); ImageDraw.Draw(lay).polygon(pts,fill=255); blend(np.array(lay)>0,c[:3],c[3])
        elif k=='mesh':
            V=op[1]; I=op[2]
            for i in range(0,len(I),3):
                a,b,c3=[V[j] for j in I[i:i+3]]
                tri([(a[0]*K,a[1]*K),(b[0]*K,b[1]*K),(c3[0]*K,c3[1]*K)],[col(a[2]),col(b[2]),col(c3[2])])
        elif k=='path':
            p=op[4]; stroke([(p[i],p[i+1]) for i in range(0,len(p),2)],col(op[1]),op[2],bool(op[3]))
        elif k=='disc':
            x,y,r=op[1:4]; c=col(op[4]); m=((xx+0.5-x*K)**2+(yy+0.5-y*K)**2)<=(r*K)**2; blend(m,c[:3],c[3])
        elif k=='circle':
            x,y,r=op[1:4]; c=col(op[4]); d=np.sqrt((xx+0.5-x*K)**2+(yy+0.5-y*K)**2); m=np.abs(d-r*K)<=op[5]*K/2; blend(m,c[:3],c[3])
        elif k=='pill':
            x,y,pw,ph=op[1:5]; c=col(op[5]); lay=Image.new('L',(w,h),0); ImageDraw.Draw(lay).rounded_rectangle([(x-pw/2)*K,(y-ph/2)*K,(x+pw/2)*K,(y+ph/2)*K],radius=ph/2*K,fill=255); blend(np.array(lay)>0,c[:3],c[3])
        elif k=='text': texts.append((len(clip),op,[cr()]))
        elif k=='clip':
            x0,y0,x1,y1=op[1:5]; cx0,cy0,cx1,cy1=cr(); clip.append((max(cx0,int(x0*K)),max(cy0,int(y0*K)),min(cx1,int(x1*K)),min(cy1,int(y1*K))))
        elif k=='unclip': clip.pop()
        # texts are drawn after their row's shapes: flush texts now when we see the next non-text op? keep order simple:
        if k!='text' and texts:
            pass
    im=Image.fromarray(np.clip(img,0,255).astype(np.uint8)).convert('RGBA')
    d=ImageDraw.Draw(im)
    for _,op,_c in texts:
        _,x,y,s,c,size,al,fit,ol=op; f=ImageFont.load_default(size=max(6,int(size*K*0.92))); cc=col(c)[:3]
        tw=d.textlength(s,font=f)
        if fit>0 and tw>fit*K: f=ImageFont.load_default(size=max(6,int(size*K*0.92*fit*K/tw))); tw=d.textlength(s,font=f)
        px=x*K-(tw/2 if al==1 else tw if al==2 else 0)
        if ol:
            for dx,dy in ((-3,0),(3,0),(0,-3),(0,3)): d.text((px+dx,y*K+dy),s,font=f,fill=col(ol)[:3]+(255,))
        d.text((px,y*K),s,font=f,fill=cc+(255,))
    im.convert('RGB').save(out)
if __name__=='__main__':
    fx,t,left,W,full,out=float(sys.argv[1]),float(sys.argv[2]),int(sys.argv[3]),float(sys.argv[4]),int(sys.argv[5]),sys.argv[6]
    render(fx,t,left,W,full,out)
