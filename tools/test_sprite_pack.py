#!/usr/bin/env python3
"""Run the real C cache and selector with actual engine state durations."""
import json
import os
import subprocess
import tempfile
from pathlib import Path
from build_smooth_imp import ROOT
from sprite_catalog import states


def main():
    manifest=json.loads((ROOT/"assets/sprite_pack/manifest.json").read_text())
    scales={g["sprite"]:g.get("texture_scale",1) for g in manifest["groups"]}
    with tempfile.TemporaryDirectory(prefix="doom-sprite-test-") as temp:
        folder=Path(temp)
        fixture=folder/"states.c"
        fixture.write_text('#include "info.h"\nstate_t states[NUMSTATES] = {\n'+
                           "\n".join(f'[{s["name"]}] = {{.tics={s["tics"]}}},' for s in states())+'\n};\n')
        executable=folder/"test"
        subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-g",
                        "-DSPRITE_ALL_STATES_FIXTURE=1",f"-DEXPECT_CYBER_SCALE={scales.get('CYBR',1)}",
                        f"-DEXPECT_SPID_SCALE={scales.get('SPID',1)}","-Ilib/ESP-DOOM/src","tests/sprite_pack.c",
                        "lib/ESP-DOOM/src/sprite_pack.c","lib/ESP-DOOM/src/r_smooth_sprites.c",str(fixture),
                        "-lz","-o",str(executable)],cwd=ROOT,check=True)
        subprocess.run([str(executable),"data/sprites.pak",str(manifest["states"])],cwd=ROOT,check=True,
                       env={**os.environ,"ASAN_OPTIONS":"detect_leaks=0"})


if __name__ == "__main__":main()
