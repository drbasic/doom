"""Convert owned Quake 1.06 PAK files into an MCU PAK for the microSD card."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess

ROOT=Path(__file__).resolve().parents[1]

def check_pak(path):
    size=path.stat().st_size
    with path.open('rb') as f:
        header=f.read(12)
        if len(header)!=12:raise ValueError(f'{path}: truncated PAK')
        magic,offset,length=struct.unpack('<4sII',header)
        if magic!=b'PACK' or length%64 or offset>size or length>size-offset:
            raise ValueError(f'{path}: invalid PAK directory')
        f.seek(offset)
        for _ in range(length//64):
            record=f.read(64);start,count=struct.unpack('<II',record[56:])
            if start>size or count>size-start:raise ValueError(f'{path}: file outside PAK')
    return size

def digest(path):
    h=hashlib.sha256()
    with path.open('rb') as f:
        for b in iter(lambda:f.read(1024*1024),b''):h.update(b)
    return h.hexdigest()

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('pak0',type=Path)
    ap.add_argument('pak1',type=Path,nargs='?')
    ap.add_argument('--output',type=Path,default=ROOT/'.tools/quake-data/microsd/PAK0.PAK')
    args=ap.parse_args()
    inputs=[p.resolve() for p in (args.pak0,args.pak1) if p]
    for p in inputs:check_pak(p)
    converter=ROOT/'.tools/quake-pak-converter'
    sources=sorted((ROOT/'.tools/quake-upstream/QuakeESP32S3/tools/MCUPackConverter').glob('*.c'))
    if not sources:raise SystemExit('Run tools/prepare_quake.py first')
    subprocess.run(['cc','-O2','-o',str(converter),*[str(p) for p in sources],'-lm'],check=True)
    output=args.output.resolve();output.parent.mkdir(parents=True,exist_ok=True)
    with output.with_suffix('.conversion.log').open('w') as log:
        subprocess.run([str(converter),*[str(p) for p in inputs],str(output)],input='\n',text=True,stdout=log,stderr=subprocess.STDOUT,check=True)
    result={'inputs':[{'name':p.name,'bytes':p.stat().st_size,'sha256':digest(p)} for p in inputs],
            'output':{'name':output.name,'bytes':check_pak(output),'sha256':digest(output)},
            'upstream_revision':'b4c8c22bae3298b98c02166116eaeb91a34ffc24','format':'MG24Quake 2.0 converted PAK'}
    output.with_suffix('.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))

if __name__=='__main__':main()
