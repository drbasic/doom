"""Back up affected flash, migrate Quake saves, then install the arcade images."""
import argparse,datetime,hashlib,json,struct,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--port',required=True);args=ap.parse_args()
    image=ROOT/'.tools/experiments/arcade';manifest=json.loads((image/'manifest.json').read_text())
    for f in manifest['files']:
        p=image/f['file'];assert p.stat().st_size==f['size'] and hashlib.sha256(p.read_bytes()).hexdigest()==f['sha256']
        assert f['offset']+f['size']<=manifest['backup_bytes']
    esptool=ROOT/'.tools/platformio/packages/tool-esptoolpy/esptool.py'
    if not esptool.is_file():esptool=Path.home()/'.platformio/packages/tool-esptoolpy/esptool.py'
    base=[sys.executable,str(esptool),'--chip','esp32s3','--port',args.port,'--baud','921600','--after','no_reset']
    stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ')
    backup=ROOT/f'.tools/backups/s3-before-arcade-{stamp}-first-{manifest["backup_bytes"]:x}.bin'
    backup.parent.mkdir(parents=True,exist_ok=True)
    subprocess.run(base+['read_flash','0',hex(manifest['backup_bytes']),str(backup)],check=True)
    data=backup.read_bytes();assert len(data)==manifest['backup_bytes']
    records={}
    for pos in range(0x8000,0x8c00,32):
        magic,typ,sub,off,size,label,flags=struct.unpack_from('<HBBII16sI',data,pos)
        if magic!=0x50aa:break
        records[label.split(b'\0')[0].decode()]=(off,size)
    metadata={'sha256':hashlib.sha256(data).hexdigest(),'bytes':len(data),'partitions':records}
    backup.with_suffix('.json').write_text(json.dumps(metadata,indent=2)+'\n')
    saves=image/'quakenvm-migrated.bin';size=manifest['quakenvm_size']
    if 'quakenvm' in records:
        offset,oldsize=records['quakenvm'];assert oldsize==size and offset+size<=len(data)
        saves.write_bytes(data[offset:offset+size])
    else:saves.write_bytes(b'\xff'*size)
    files=sorted(manifest['files'],key=lambda x:x['offset'])
    command=base+['write_flash','--flash_mode','keep','--flash_freq','keep','--flash_size','keep']
    for f in files:command += [hex(f['offset']),str(image/f['file'])]
    command += [hex(manifest['quakenvm_offset']),str(saves)]
    subprocess.run(command,check=True)
    (image/'installed.json').write_text(json.dumps({'backup':str(backup),'installed_at':stamp,'quakenvm_sha256':hashlib.sha256(saves.read_bytes()).hexdigest()},indent=2)+'\n')
    print('Installed; backup:',backup)
    print('Controller remains in download mode; reset it to start the chooser.')

if __name__=='__main__':main()
