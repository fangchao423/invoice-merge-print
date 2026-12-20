# -*- coding: utf-8 -*-
"""纯标准库生成应用图标 icon.ico：蓝色圆角底 + 白色打印机 + 纸张"""
import zlib, struct, math

S = 256
buf = bytearray(S*S*4)

def blend(x, y, c, a=255):
    if x<0 or y<0 or x>=S or y>=S: return
    i = (y*S+x)*4
    if a==255:
        buf[i:i+4] = bytes(c)
    else:
        for k in range(3):
            buf[i+k] = (buf[i+k]*(255-a) + c[k]*a)//255
        buf[i+3] = max(buf[i+3], a)

def rrect(x0,y0,x1,y1,r,c,a=255):
    # 圆角矩形填充
    for y in range(max(0,int(y0)), min(S,int(y1)+1)):
        for x in range(max(0,int(x0)), min(S,int(x1)+1)):
            cx = min(max(x, x0+r), x1-r); cy = min(max(y, y0+r), y1-r)
            if (x-cx)**2 + (y-cy)**2 <= r*r:
                blend(x,y,c,a)

def line(x0,y0,x1,y1,w,c):
    sx,sy = x1-x0, y1-y0; n=max(abs(sx),abs(sy))*3 or 1
    for t in range(n+1):
        px,py = x0+sx*t/n, y0+sy*t/n
        for dy in range(-w,w+1):
            for dx in range(-w,w+1):
                if dx*dx+dy*dy<=w*w: blend(int(px+dx),int(py+dy),c)

# 背景圆角方 + 对角渐变
for y in range(S):
    for x in range(S):
        cx=min(max(x,44),212); cy=min(max(y,44),212)
        if (x-cx)**2+(y-cy)**2<=44**2:
            t=(x+y)/(2*S)
            blend(x,y,(int(59-24*t),int(130-56*t),int(246-30*t)))

# 纸张（从打印机上方探出）
rrect(82,46,174,132,8,(255,255,255))
# 纸张上的文字线条（浅蓝灰）
for yy,ww,col in [(66,58,(191,205,224)),(82,72,(203,214,230)),(98,46,(203,214,230))]:
    rrect(98,yy,98+ww,yy+5,2,col)

# 打印机主体
rrect(50,116,206,200,14,(255,255,255))
# 顶部进纸槽阴影
rrect(50,116,206,132,8,(226,232,240))
# 出纸口（蓝色横条）
rrect(72,150,184,166,5,(37,99,235))
# 指示灯
rrect(178,178,190,190,6,(34,197,94))
# 底部支脚
rrect(62,200,80,212,4,(226,232,240))
rrect(176,200,194,212,4,(226,232,240))

# ---- 写 PNG ----
def chunk(t,d):
    return struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d)&0xffffffff)
raw=bytearray()
for y in range(S):
    raw.append(0); raw+=buf[y*S*4:(y+1)*S*4]
png=b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',S,S,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(bytes(raw),9))+chunk(b'IEND',b'')

# ---- ICO 容器（PNG 载荷，Vista+）----
sizes=[256,128,64,48,32,16]
entries=[]
for sz in sizes:
    if sz==256:
        data=png; wh=bytes([0,0])
    else:
        # 用最近邻缩放生成各尺寸 PNG
        b2=bytearray(sz*sz*4)
        for y in range(sz):
            for x in range(sz):
                sx=min(S-1,x*S//sz); sy=min(S-1,y*S//sz)
                b2[(y*sz+x)*4:(y*sz+x)*4+4]=buf[(sy*S+sx)*4:(sy*S+sx)*4+4]
        r2=bytearray()
        for y in range(sz):
            r2.append(0); r2+=b2[y*sz*4:(y+1)*sz*4]
        data=b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',sz,sz,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(bytes(r2),9))+chunk(b'IEND',b'')
        wh=bytes([sz,sz])
    entries.append((wh,data))
hdr=struct.pack('<HHH',0,1,len(entries))
off=6+16*len(entries)
dirs=b''; imgs=b''
for wh,data in entries:
    dirs+=wh+bytes([0,0])+struct.pack('<HHII',1,32,len(data),off)
    imgs+=data; off+=len(data)
open('icon.ico','wb').write(hdr+dirs+imgs)
open('icon.png','wb').write(png)
print('icon.ico / icon.png generated', len(hdr+dirs+imgs),'bytes')
