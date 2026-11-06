"""PlatformIO pre-script: stage only the WAD actually used by the playlist."""
from pathlib import Path
import shutil
import sys

Import("env")
from SCons.Script import COMMAND_LINE_TARGETS

if any(t in COMMAND_LINE_TARGETS for t in ("buildfs", "uploadfs", "uploadfsota")):
    project = Path(env.subst("$PROJECT_DIR"))
    sys.path.insert(0, str(project / "tools"))
    from filesystem_layout import files, capacity
    source = project / "data"
    target = project / ".pio/filesystem-stage" / env.subst("$PIOENV")
    selected = files(source)
    total = sum(p.stat().st_size for p in selected)
    available = capacity(project / "partitions.csv")
    if total + 512 * 1024 > available:
        raise RuntimeError(f"LittleFS payload {total:,} exceeds {available:,} bytes with metadata reserve")
    if target.exists(): shutil.rmtree(target)
    for p in selected:
        dest = target / p.relative_to(source)
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(p, dest)
    env.Replace(PROJECT_DATA_DIR=str(target))
    print(f"LittleFS staging: {len(selected)} files, {total:,}/{available:,} bytes; original data retained")
