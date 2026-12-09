"""Build the chooser and games, then assemble a checked flash manifest."""
from pathlib import Path
import hashlib,json,os,shutil,subprocess,sys
from build_quake import find_pio
ROOT=Path(__file__).resolve().parents[1]

def main():
    subprocess.run([sys.executable,str(ROOT/'tools/build_quake.py'),'--project',str(ROOT/'firmware/launcher')],check=True)
    subprocess.run([sys.executable,str(ROOT/'tools/build_quake.py')],check=True)
    subprocess.run([sys.executable,str(ROOT/'tools/build_stunts.py')],check=True)
    env=os.environ.copy();env['PLATFORMIO_CORE_DIR']=str(ROOT/'.tools/platformio');env['PLATFORMIO_BUILD_DIR']=str(ROOT/'.pio/arcade-doom-build')
    pio=find_pio()
    if not pio:raise SystemExit('PlatformIO is required for the Doom build')
    subprocess.run([pio,'run','-d',str(ROOT),'-e','doom-arcade'],env=env,check=True)
    assemble()

def assemble():
    output=ROOT/'.tools/experiments/arcade';output.mkdir(parents=True,exist_ok=True)
    launcher=ROOT/'firmware/launcher/.pio/build/matrix';quake=ROOT/'firmware/quake/.pio/build/matrix'
    stunts=ROOT/'firmware/stunts/.pio/build/matrix'
    sources=[(launcher/'bootloader/bootloader.bin','bootloader.bin',0),
             (launcher/'partition_table/partition-table.bin','partitions.bin',0x8000),
             (launcher/'ArcadeLauncher.bin','launcher.bin',0x10000),
             (ROOT/'.pio/arcade-doom-build/doom-arcade/DoomMatrix.bin','doom.bin',0x210000),
             (quake/'QuakeMatrix.bin','quake.bin',0x410000),
             (stunts/'StuntsMatrix.bin','stunts.bin',0x6a0000)]
    assert (ROOT/'firmware/launcher/partitions.csv').read_bytes()==(ROOT/'partitions-multigame.csv').read_bytes()
    assert (ROOT/'firmware/quake/partitions.csv').read_bytes()==(ROOT/'partitions-multigame.csv').read_bytes()
    result=[]
    for source,name,offset in sources:
        dest=output/name;shutil.copy2(source,dest)
        if name in ('launcher.bin','doom.bin','quake.bin','stunts.bin'):assert dest.stat().st_size<=0x200000
        result.append({'file':name,'offset':offset,'size':dest.stat().st_size,'sha256':hashlib.sha256(dest.read_bytes()).hexdigest()})
    blank=output/'boot-default.bin';blank.write_bytes(b'\xff'*0x2000)
    result.append({'file':blank.name,'offset':0xe000,'size':blank.stat().st_size,'sha256':hashlib.sha256(blank.read_bytes()).hexdigest()})
    (output/'manifest.json').write_text(json.dumps({'files':result,'backup_bytes':0x8a0000,'quakenvm_offset':0x610000,'quakenvm_size':0x90000},indent=2)+'\n')
    print('Arcade images assembled:',output)

if __name__=='__main__':main()
