"""Build Quake using an isolated ESP-IDF installation, without changing Doom's SDK."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[1]
CORE=ROOT/'.tools/quake-platformio'
PROJECT=ROOT/'firmware/quake'
BUILD=PROJECT/'.pio/build/matrix'

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--pio',default=str(Path.home()/'.platformio/penv/bin/pio') if (Path.home()/'.platformio/penv/bin/pio').exists() else shutil.which('pio'))
    ap.add_argument('--project',type=Path,default=PROJECT)
    args=ap.parse_args()
    project=args.project.resolve()
    build=project/'.pio/build/matrix'
    subprocess.run([sys.executable,str(ROOT/'tools/prepare_quake.py')],check=True)
    env=os.environ.copy();env['PLATFORMIO_CORE_DIR']=str(CORE)
    if not (build/'build.ninja').exists():
        log=ROOT/'.tools/quake-bootstrap.log'
        with log.open('w') as f:
            result=subprocess.run([args.pio,'run','-d',str(project)],env=env,stdout=f,stderr=subprocess.STDOUT)
        if result.returncode and not ('SCons.Tool.FortranCommon' in log.read_text() and (build/'build.ninja').exists()):
            raise SystemExit(f'Quake SDK bootstrap failed; see {log}')
        if result.returncode:print('PlatformIO configured IDF; using native Ninja after its SCons import error.')
    packages=CORE/'packages'
    python=CORE/'penv/.espidf-5.5.5/bin/python'
    if subprocess.run([str(python),'-c','import esptool'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL).returncode:
        subprocess.run([str(CORE/'penv/bin/uv'),'pip','install','--python',str(python),'esptool==5.3.0'],check=True)
    env['IDF_PATH']=str(packages/'framework-espidf')
    env['PATH']=os.pathsep.join([str(packages/'toolchain-xtensa-esp-elf/bin'),str(packages/'tool-cmake/bin'),str(packages/'tool-ninja'),env.get('PATH','')])
    subprocess.run([str(packages/'tool-ninja/ninja'),'-C',str(build),'-j',str(min(8,os.cpu_count() or 2))],env=env,check=True)
    import re
    name=re.search(r'project\((\w+)\)',(project/'CMakeLists.txt').read_text()).group(1)
    binary=build/(name+'.bin')
    print(f'Built {binary}: {binary.stat().st_size:,} bytes')

if __name__=='__main__':main()
