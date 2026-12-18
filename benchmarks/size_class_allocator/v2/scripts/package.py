"""Archive raw evidence and published reports, excluding binaries and caches."""
import hashlib
import json
from pathlib import Path
import sys
import zipfile
r=Path(sys.argv[1]).resolve()
docs=Path(__file__).resolve().parent.parent
prefix="MyCppAllocator_V2_Benchmark"
target=r.parent.parent/(prefix+".zip")
if target.exists():
    target=target.with_name(prefix+"_"+r.name+".zip")
if target.exists():raise FileExistsError(target)
required=["manifest.json","experiment_matrix.csv","processed/inventory.json","environment/source.sha256",
          "source_snapshot/baseline.json","logs/debug-v1-ctest.log","logs/debug-v2-ctest.log"]
for path in required:
    assert (r/path).is_file(),path
for path in ["README.md","README.zh-CN.md","CMakeLists.txt","scripts/run.py","scripts/summarize.py","scripts/plot.py"]:
    assert (docs/path).is_file(),path
entries={}
def add_tree(path,relative):
    for item in sorted(path.rglob("*")):
        if item.is_symlink():raise ValueError(f"symlink {item}")
        if item.is_file():
            rel=item.relative_to(path)
            if "__pycache__" in rel.parts or item.suffix in [".pyc",".o",".a",".so",".zip"]:
                continue
            name=(Path(relative)/rel).as_posix()
            entries[name]=item
for folder in ["raw","processed","environment","assembly","logs","source_snapshot","figures"]:
    add_tree(r/folder,folder)
for name in ["manifest.json","supplemental_manifest.json","experiment_matrix.csv"]:
    if (r/name).exists():entries[name]=r/name
add_tree(r/"figures","run_figures")
for folder in ["scripts","data","figures"]:
    add_tree(docs/folder,folder)
for item in docs.iterdir():
    if item.is_file() and item.suffix in [".cpp",".hpp",".md",".txt"]:
        entries[item.name]=item
for line in (r/"environment/source.sha256").read_text().splitlines():
    h,rel=line.split("  ",1)
    assert hashlib.sha256((r/"source_snapshot"/rel).read_bytes()).hexdigest()==h,rel
inventory=json.loads((r/"processed/inventory.json").read_text())
assert inventory["formal_speed_cases"]==240 and inventory["formal_speed_repetitions"]>=1200
assert inventory["memory_distinct_conditions"]==80 and inventory["latency_cases"]==26
assert inventory["operation_samples"]>=12000000
hashes=[]
with zipfile.ZipFile(target,"x",compression=zipfile.ZIP_DEFLATED,compresslevel=6) as z:
    for rel,path in sorted(entries.items()):
        data=path.read_bytes()
        hashes.append(hashlib.sha256(data).hexdigest()+"  "+rel)
        z.writestr(prefix+"/"+rel,data)
    z.writestr(prefix+"/SHA256SUMS","\n".join(hashes)+"\n")
with zipfile.ZipFile(target) as z:
    assert z.testzip() is None
    for line in hashes:
        h,rel=line.split("  ",1)
        assert hashlib.sha256(z.read(prefix+"/"+rel)).hexdigest()==h
digest=hashlib.sha256(target.read_bytes()).hexdigest()
target.with_suffix(".zip.sha256").write_text(digest+"  "+target.name+"\n")
print(target,target.stat().st_size,digest,len(entries)+1)
