"""Give the arcade DOOM image the same naming convention as the other games."""
Import("env")
env.Replace(PROGNAME="DoomMatrix")

from pathlib import Path
project = Path(env.subst("$PROJECT_DIR"))
import sys
sys.path.insert(0, str(project / "tools"))
from arcade_wifi_key import prepare
prepare()
env.Append(CPPPATH=[str(project / ".tools")])
