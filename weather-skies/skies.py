import json
W=466
def grad(id,stops,v=True):
    s=''.join(f'<stop offset="{o}" stop-color="{c}"/>' for o,c in stops)
    return f'<linearGradient id="{id}" x1="0" y1="0" x2="0" y2="1">{s}</linearGradient>'
def cloud(x,y,s,c,o=1):
    return f'<g fill="{c}" opacity="{o}"><ellipse cx="{x}" cy="{y}" rx="{90*s}" ry="{30*s}"/><ellipse cx="{x-35*s}" cy="{y-18*s}" rx="{45*s}" ry="{34*s}"/><ellipse cx="{x+25*s}" cy="{y-28*s}" rx="{55*s}" ry="{42*s}"/></g>'
def drops(c,n=26,ln=24,seed=3):
    import random; r=random.Random(seed); out=[]
    for i in range(n):
        x=r.randint(20,446); y=r.randint(150,450)
        out.append(f'<path d="M{x} {y} l-7 {ln}" stroke="{c}" stroke-width="3" stroke-linecap="round"/>')
    return ''.join(out)
def flakes(n=40,seed=5):
    import random; r=random.Random(seed)
    return ''.join(f'<circle cx="{r.randint(15,451)}" cy="{r.randint(120,455)}" r="{r.choice([2.5,3.5,4.5])}" fill="#FFFFFF" opacity=".85"/>' for _ in range(n))
def stars(n=50,seed=7):
    import random; r=random.Random(seed)
    return ''.join(f'<circle cx="{r.randint(15,451)}" cy="{r.randint(15,300)}" r="{r.choice([1,1.5,2])}" fill="#FFFFFF" opacity="{r.choice([.5,.7,.9])}"/>' for _ in range(n))
SK={
 "sun": grad('g',[(0,'#2E8FE0'),(1,'#9ED6F7')])+'<radialGradient id="s"><stop offset="0" stop-color="#FFF7C8"/><stop offset=".45" stop-color="#FFD54A"/><stop offset="1" stop-color="#FFD54A" stop-opacity="0"/></radialGradient>', 
}
def svg(defs, body):
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{W}" viewBox="0 0 {W} {W}"><defs>{defs}</defs>{body}<rect width="{W}" height="{W}" fill="#000" opacity=".38"/></svg>'
out={
 "sun": svg(SK["sun"], '<rect width="466" height="466" fill="url(#g)"/><circle cx="330" cy="120" r="130" fill="url(#s)"/>'+cloud(120,350,1,'#FFFFFF',.85)),
 "cloud": svg(grad('g',[(0,'#6F8FAF'),(1,'#B9CBDC')]), '<rect width="466" height="466" fill="url(#g)"/>'+cloud(150,140,1.4,'#E8EEF4',.95)+cloud(340,230,1.6,'#D3DCE6',.95)+cloud(170,360,1.3,'#F2F5F8',.9)),
 "rain": svg(grad('g',[(0,'#36414F'),(1,'#6C7A8B')]), '<rect width="466" height="466" fill="url(#g)"/>'+cloud(170,110,1.5,'#9AA6B4')+cloud(330,90,1.4,'#8794A3')+drops('#C9D6E6')),
 "storm": svg(grad('g',[(0,'#1E2430'),(1,'#4A5363')]), '<rect width="466" height="466" fill="url(#g)"/>'+cloud(170,110,1.6,'#5E6878')+cloud(330,95,1.5,'#525C6C')+'<path d="M250 160 L215 260 L248 260 L222 360 L300 230 L262 230 L290 160 Z" fill="#FFE066"/>'+drops('#AFC0D4',18,22,9)),
 "snow": svg(grad('g',[(0,'#8FA6BF'),(1,'#E3ECF4')]), '<rect width="466" height="466" fill="url(#g)"/>'+cloud(170,100,1.4,'#F4F7FA')+cloud(330,90,1.3,'#E6ECF2')+flakes()+'<path d="M0 410 C120 380 300 400 466 380 L466 466 L0 466 Z" fill="#FFFFFF"/>'),
 "fog": svg(grad('g',[(0,'#A9B3BC'),(1,'#D9DEE2')]), '<rect width="466" height="466" fill="url(#g)"/>'+''.join(f'<rect x="{x}" y="{y}" width="{w}" height="22" rx="11" fill="#FFFFFF" opacity=".55"/>' for x,y,w in [(30,150,300),(140,200,300),(10,250,360),(110,300,330),(40,350,280)])),
 "night": svg(grad('g',[(0,'#0B1230'),(1,'#2B2F63')]), '<rect width="466" height="466" fill="url(#g)"/>'+stars()+'<circle cx="320" cy="120" r="44" fill="#F4EFD8"/><circle cx="342" cy="106" r="40" fill="#121A3E"/>'),
 "night-cloud": svg(grad('g',[(0,'#141A33'),(1,'#3A3F5E')]), '<rect width="466" height="466" fill="url(#g)"/>'+stars(18,11)+'<circle cx="320" cy="120" r="40" fill="#E8E3CC" opacity=".7"/>'+cloud(180,170,1.5,'#4C5272',.95)+cloud(340,260,1.6,'#555B7C',.95)+cloud(150,380,1.4,'#474D6C',.95)),
}
import os
for k,v in out.items(): open(f'out/{k}.svg','w').write(v)
html='<!doctype html><body style="background:#111"><script>const names='+json.dumps(list(out))+''';
(async()=>{for(const n of names){const img=new Image();img.src='out/'+n+'.svg';await img.decode();const c=document.createElement('canvas');c.width=c.height=466;const x=c.getContext('2d');x.drawImage(img,0,0);x.globalCompositeOperation='destination-in';x.beginPath();x.arc(233,233,233,0,7);x.fillStyle='#000';x.fill();
const b=await new Promise(r=>c.toBlob(r,'image/png'));await fetch('/save?n='+n,{method:'POST',body:b});const im=document.createElement('img');im.src=URL.createObjectURL(b);im.width=200;document.body.append(im);}document.title='done';})();</script>'''
open('render.html','w').write(html)
