"""Verify the recorded Qd100Q menu command cannot launch a missing mod map."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
s = (root / 'firmware/quake/main/matrix_arcade.c').read_text()
a = s.index('int matrixDemoStuffText(')
b = s.index('\nvoid matrixStartDemos', a)
function = s[a:b]
host = (root / '.tools/quake-matrix-src/quake/host.c').read_text()
a = host.index('void Host_EndGame(char *message, ...)')
b = host.index('\n/*', a)
end_game = host[a:b]
program = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <cstdlib>
#define USE_MORE_STACK 1
#define HOST_ABORT_SERVER 0
struct { struct { bool demoplayback; int demonum, state; } cls; } state;
auto *_g = &state;
struct { bool active; } sv;
int ca_dedicated=2, queued;
void Con_DPrintf(const char *, ...) {}
void Host_ShutdownServer(bool) { sv.active=false; }
void Sys_Error(const char *, ...) { abort(); }
void CL_StopPlayback() { state.cls.demoplayback=false; }
void CL_NextDemo() { ++queued; }
void CL_Disconnect() { state.cls.demoplayback=false; }
'''+function+end_game+r'''
int main() {
    state.cls.demoplayback=true;state.cls.demonum=1;
    Host_EndGame((char*)"demo ended");
    assert(queued==1 && !state.cls.demoplayback);
    state.cls.demoplayback=true;
    assert(matrixDemoStuffText("map qd1qmenu\n"));
    assert(matrixDemoStuffText(" \tmap qd1qmenu\r\n"));
    assert(!matrixDemoStuffText("scr_conspeed 99999\n"));
    assert(!matrixDemoStuffText("map e1m2\n"));
    assert(!matrixDemoStuffText("map qd1qmenu_other\n"));
    assert(!matrixDemoStuffText("map qd1qmenu;echo x\n"));
    state.cls.demoplayback=false;
    assert(!matrixDemoStuffText("map qd1qmenu\n"));
    state.cls.demoplayback=true;state.cls.demonum=-1;
    assert(!matrixDemoStuffText("map qd1qmenu\n"));
}
'''
with tempfile.TemporaryDirectory(prefix='quake-demo-test-') as tmp:
    source=Path(tmp)/'test.cpp';source.write_text(program)
    binary=Path(tmp)/'test'
    subprocess.run(['c++','-std=c++17','-fsanitize=undefined',str(source),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
print('Quake demo command tests passed')
