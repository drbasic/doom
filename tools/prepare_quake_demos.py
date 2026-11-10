"""Append vetted protocol-15 pro demos to the converted Quake PAK."""
from pathlib import Path
import hashlib
import json
import shutil
import struct
import urllib.request
import zipfile

ROOT=Path(__file__).resolve().parents[1]
DATA=ROOT/'.tools/quake-demos'
SOURCES={
 'all_1949.zip':('https://quake.speeddemosarchive.com/quake/qdq/demos/all_1949.zip','2683f1da2daaf61742bf7b38aa96f45bd0953730d765d970602ca4966d9d31f7'),
 'Qd100Q.zip':('https://quake.speeddemosarchive.com/quake/qdq/demos/Qd100Q.zip','df205f914c6368af0124033156a98e710fb27079cc7c1a4eb8426a2480fcfedc'),
}

def pak_entries(data):
 magic,offset,size=struct.unpack_from('<4sII',data)
 if magic!=b'PACK' or size%64 or offset+size>len(data):raise ValueError('Bad PAK directory')
 result=[]
 for pos in range(offset,offset+size,64):
  raw=data[pos:pos+64];name=raw[:56].split(b'\0')[0].decode('ascii');a,b=struct.unpack_from('<II',raw,56)
  if a+b>len(data):raise ValueError('PAK data out of bounds')
  result.append((name,a,b,raw))
 return result

def demo_info(data,available):
 end=data.index(b'\n');int(data[:end]);pos=end+1;frames=0;maximum=0;serverinfo=None
 while pos<len(data):
  if pos+16>len(data):raise ValueError('Truncated DEM frame')
  size=struct.unpack_from('<I',data,pos)[0];pos+=16
  if size>6500 or pos+size>len(data):raise ValueError('DEM message too large or truncated')
  msg=data[pos:pos+size];pos+=size;frames+=1;maximum=max(maximum,size)
  if serverinfo is None:
   at=msg.find(b'\x0b\x0f\x00\x00\x00')
   if at>=0:
    cursor=at+7
    def string():
     nonlocal cursor
     e=msg.index(b'\0',cursor);s=msg[cursor:e].decode('ascii');cursor=e+1;return s
    title=string();models=[];sounds=[]
    while (s:=string()):models.append(s)
    while (s:=string()):sounds.append(s)
    missing=[s for s in models if not s.startswith('*') and s not in available]
    missing += ['sound/'+s for s in sounds if 'sound/'+s not in available]
    if missing:raise ValueError(f'Demo requires non-base assets: {missing}')
    serverinfo={'protocol':15,'map':models[0],'title':title}
 if not serverinfo:raise ValueError('No NetQuake protocol-15 serverinfo')
 return dict(serverinfo,frames=frames,max_message_bytes=maximum)

def main():
 DATA.mkdir(parents=True,exist_ok=True)
 for name,(url,sha) in SOURCES.items():
  p=DATA/name
  if not p.exists():urllib.request.urlretrieve(url,p)
  if hashlib.sha256(p.read_bytes()).hexdigest()!=sha:raise ValueError(f'{name}: SHA-256 mismatch')
 base=ROOT/'.tools/quake-data/microsd/PAK0.PAK';data=base.read_bytes();entries=pak_entries(data);available={x[0] for x in entries}
 with zipfile.ZipFile(DATA/'Qd100Q.zip') as z:raw=z.read('PAK1.PAK');credits=z.read('QD100Q.TXT')
 first_person={name:raw[a:a+b] for name,a,b,_ in pak_entries(raw) if name.endswith('.dem')}
 names=[f'e{episode}m{level}.dem' for episode,count in ((1,8),(2,7),(3,7),(4,8)) for level in range(1,count+1)]+['end.dem']
 demos=[(name,first_person[name],'Quake done 100% Quick, first-person') for name in names]
 with zipfile.ZipFile(DATA/'all_1949.zip') as z:
  demos.append(('all_1949.dem',z.read('ALL_1949.DEM'),'Quake done Quick 19:49, first-person'));speedcredits=z.read('ALL_1949.TXT')
 assert len(demos)==32
 out=ROOT/'.tools/quake-data/arcade-sd';out.mkdir(parents=True,exist_ok=True)
 output=out/'PAK0.PAK';records=[x[3] for x in entries];manifest=[]
 with output.open('wb') as f:
  f.write(data)
  for name,dem,title in demos:
   info=demo_info(dem,available);offset=f.tell();f.write(dem)
   records.append(struct.pack('<56sII',name.encode(),offset,len(dem)))
   manifest.append(dict(name=name,collection=title,bytes=len(dem),sha256=hashlib.sha256(dem).hexdigest(),**info))
  directory=f.tell()
  for record in records:f.write(record)
  f.seek(0);f.write(struct.pack('<4sII',b'PACK',directory,len(records)*64))
 (out/'QDEMO.TXT').write_text(''.join(name[:-4]+'\n' for name,_,_ in demos))
 (out/'QD100Q.TXT').write_bytes(credits);(out/'ALL_1949.TXT').write_bytes(speedcredits)
 (out/'demos.json').write_text(json.dumps({'sources':SOURCES,'demos':manifest,'pak_bytes':output.stat().st_size,'pak_sha256':hashlib.sha256(output.read_bytes()).hexdigest()},indent=2)+'\n')
 print(f'{len(demos)} first-person demos validated; PAK {output.stat().st_size:,} bytes: {output}')

if __name__=='__main__':main()
