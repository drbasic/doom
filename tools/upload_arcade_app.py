"""Update one installed arcade game without overwriting the factory chooser."""
import argparse,struct,subprocess,sys,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
OFFSETS={'doom':0x210000,'quake':0x410000,'stunts':0x6a0000,'launcher':0x10000}
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--port',required=True);p.add_argument('--game',choices=OFFSETS,required=True);p.add_argument('--image',type=Path,required=True);a=p.parse_args()
    if a.image.stat().st_size>0x200000:raise SystemExit('Application exceeds its 2 MiB slot')
    tool=ROOT/'.tools/platformio/packages/tool-esptoolpy/esptool.py'
    if not tool.is_file():tool=Path.home()/'.platformio/packages/tool-esptoolpy/esptool.py'
    base=[sys.executable,str(tool),'--chip','esp32s3','--port',a.port,'--baud','921600']
    with tempfile.TemporaryDirectory(prefix='arcade-partitions-') as tmp:
        table=Path(tmp)/'partitions.bin'
        subprocess.run(base+['--after','no_reset','read_flash','0x8000','0x1000',str(table)],check=True)
        raw=table.read_bytes();found={}
        for pos in range(0,0xc00,32):
            magic,typ,sub,off,size,label,flags=struct.unpack_from('<HBBII16sI',raw,pos)
            if magic!=0x50aa:break
            if typ==0:found[label.split(b'\0')[0].decode()]=(off,size)
        if found.get(a.game)!=(OFFSETS[a.game],0x200000):raise SystemExit('Install the full arcade layout with tools/flash_arcade.py first')
    subprocess.run(base+['write_flash','--flash_mode','keep','--flash_freq','keep','--flash_size','keep',hex(OFFSETS[a.game]),str(a.image)],check=True)
if __name__=='__main__':main()
