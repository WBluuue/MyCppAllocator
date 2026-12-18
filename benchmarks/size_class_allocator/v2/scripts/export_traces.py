"""Export actual common trace inputs using each measured header snapshot and compare bytes."""
import gzip
import hashlib
import json
from pathlib import Path
import shlex
import shutil
import subprocess as sp
import sys
r=Path(sys.argv[1]).resolve()
source=Path(__file__).resolve().parent.parent/"trace_dump.cpp"
commands=json.loads((r/"environment/compile_commands.json").read_text())
paths=[]
for v in [1,2]:
    command=next(x for x in commands if x["file"].endswith("/mapping.cpp") and f"mapping_v{v}.dir" in x["command"])
    argv=shlex.split(command["command"])
    orig=argv.index("-c")
    argv[orig+1]=str(source)
    argv.pop(orig)
    argv[argv.index("-o")+1]=str(r/"tmp"/f"trace_v{v}")
    argv.insert(1,"-I"+str(r/"source_snapshot/harness"))
    block=(r/"build/release/bench/build.ninja").read_text().split(f"build bin/mapping_v{v}:",1)[1].split("\n\n",1)[0]
    libs=next(line.strip().split("=",1)[1] for line in block.splitlines() if line.strip().startswith("LINK_LIBRARIES ="))
    argv.extend(shlex.split(libs))
    sp.run(argv,check=True)
    path=r/"tmp"/f"trace_v{v}.csv"
    with path.open("wb") as f:sp.run([str(r/"tmp"/f"trace_v{v}")],stdout=f,check=True)
    paths.append(path)
a,b=[p.read_bytes() for p in paths]
assert a==b,"Trace divergence across versions"
out=r/"raw"/"request_traces.csv.gz"
assert not out.exists()
with paths[0].open("rb") as f,gzip.open(out,"wb") as z:shutil.copyfileobj(f,z)
(r/"environment/trace_validation.txt").write_text(f"Common trace exports V1 and V2 match byte-for-byte.\nRows: {a.count(bytes([10]))-1}\nUncompressed SHA-256: {hashlib.sha256(a).hexdigest()}\n")
print((r/"environment/trace_validation.txt").read_text())
