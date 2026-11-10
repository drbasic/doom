"""Exercise the prepared engine's console animation with professional-demo CVARs."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
engine = root / '.tools/quake-matrix-src/quake'
source = (engine / 'screen.c').read_text()
start = source.index('void SCR_SetUpToDrawConsole(void)')
body = source.index('{', start)
end, depth = body + 1, 1
while depth:
    depth += (source[end] == '{') - (source[end] == '}')
    end += 1
function = source[start:end]
declaration = re.search(r'^CVARDECLEXT\(scr_conspeed,.*;', (engine / 'cvar.h').read_text(), re.M).group()
harness = r'''
#include <cassert>
#include <limits>
#define TYPE_CV_FLOAT float
#define TYPE_CV_SHORT short
#define CVARDECLEXT(name, initial, save, notify, type) TYPE_##type name;
#define VID_HEIGHT 200
#define VID_WIDTH 320
#define VID_NUMPAGES 1
#define SIGNONS 4
struct { struct { void *worldmodel; } cl; struct { int signon; } cls; } state;
auto *_g = &state;
bool scr_drawloading, con_forcedup;
float scr_conlines, scr_con_current, host_frametime;
int key_dest, key_console=1, clearconsole, clearnotify, con_notifylines, scr_copytop;
void Con_CheckResize() {}
void Sbar_Changed() {}
void Draw_TileClear(int x, int y, int width, int height) {
    assert(y >= 0 && y <= VID_HEIGHT);
    assert(height >= 0 && y + height <= VID_HEIGHT);
}
'''
checks = r'''
int main() {
    state.cl.worldmodel = &state;
    state.cls.signon = SIGNONS;
    scr_con_current = 200;
    host_frametime = 0.03f;
    scr_conspeed = 99999; // svc_stufftext in Qd100Q e1m1.dem
    SCR_SetUpToDrawConsole();
    assert(scr_con_current == 0); // old signed-short CVAR grew past the screen
    key_dest = key_console;
    SCR_SetUpToDrawConsole();
    assert(scr_con_current == 100);
    key_dest = 0;
    for (float invalid : {-1.f, 3277.f, std::numeric_limits<float>::infinity(),
                         std::numeric_limits<float>::quiet_NaN()}) {
        scr_con_current = invalid;
        SCR_SetUpToDrawConsole();
        assert(scr_con_current >= 0 && scr_con_current <= VID_HEIGHT);
    }
}
'''
with tempfile.TemporaryDirectory(prefix='quake-console-test-') as tmp:
    src = Path(tmp) / 'console.cpp'
    src.write_text('#include <initializer_list>\n' + harness + declaration + '\n' + function + checks)
    binary = Path(tmp) / 'console'
    subprocess.run(['c++', '-std=c++17', '-fsanitize=undefined', str(src), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print('Quake console: professional-demo speed, menu animation and framebuffer bounds passed')
