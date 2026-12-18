"""Replay the archived MixedBypass sampler and split full-batch upstream bytes."""
import argparse
import csv
import gzip
import json
from pathlib import Path

N = 4096
ARMS = ("V1Direct", "V2Direct", "V1PMR", "V2PMR", "StdPool", "NewDelete")
BINS = ("0-99", "100-199", "200-299", "300+")


def check(ok, message):
    if not ok:
        raise ValueError(message)


def write(path, rows):
    with path.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, rows[0].keys(), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def memory(raw, repeats):
    snapshots = {}
    for version in ("V1", "V2"):
        for rep in range(1, repeats + 1):
            path = raw / "memory" / f"r{rep:02d}_{version}.csv"
            with path.open() as stream:
                rows = list(csv.DictReader(stream))
            check(all(row["version"] == version for row in rows), path)
            check(snapshots.setdefault(version, rows) == rows, f"Snapshot mismatch in {path}")

    breakdown, checkpoints = [], {}
    for version, rows in snapshots.items():
        for row in rows:
            n = int(row["n"])
            if (row["mode"], row["workload"], n) == ("Churn", "MixedBypass", N):
                if row["phase"] in ("full", "churn"):
                    step = int(row["step"])
                    state = tuple(int(row[k]) for k in ("requested", "unpooled_objects", "unpooled_requested"))
                    check(checkpoints.setdefault(step, state) == state, f"Trace mismatch at {step}")
            if (row["mode"], row["phase"]) != ("Batch", "full"):
                continue
            requested = int(row["requested"])
            fragmentation = int(row["live_block"]) - requested
            unused = int(row["chunk_bytes"]) - int(row["pooled_block"])
            upstream = int(row["outstanding"])
            check(fragmentation == int(row["fragmentation_bytes"]) and min(fragmentation, unused) >= 0
                  and requested + fragmentation + unused == upstream, row)
            breakdown.append(dict(version=version, workload=row["workload"], n=n, repetitions=repeats,
                                  requested_B=requested, fragmentation_B=fragmentation,
                                  unused_chunk_B=unused, upstream_B=upstream))
    check(len(breakdown) == 72 and len(checkpoints) == 33, "Incomplete B2 matrix")
    return breakdown, checkpoints


def replay(path, samples, checkpoints):
    requests, slots = [], []
    with gzip.open(path, "rt") as stream:
        for row in csv.DictReader(stream):
            if int(row["n"]) != N:
                continue
            if row["kind"] == "Request" and row["workload"] == "MixedBypass":
                size, align = int(row["bytes"]), int(row["alignment"])
                check(int(row["index"]) == len(requests) and align > 0 and not align & (align - 1), row)
                requests.append((size, "U" if size > 512 or align > 64 else "P"))
            elif row["kind"] == "ChurnSlot":
                slot = int(row["value"])
                check(int(row["index"]) == len(slots) and 0 <= slot < N, row)
                slots.append(slot)
    check(len(requests) == len(slots) == N, "Expected a complete request/slot cycle")

    # Each live pointer has a unique slot. Reuse the slot ID only after its old return.
    live = requests.copy()
    records = [i for i, (_, kind) in enumerate(live) if kind == "U"]
    labels = []
    for step in range(N + samples):
        if step in checkpoints:
            check(len(set(records)) == len(records) and
                  set(records) == {i for i, (_, kind) in enumerate(live) if kind == "U"}, step)
            check((sum(size for size, _ in live), len(records), sum(live[i][0] for i in records))
                  == checkpoints[step], f"B2 replay mismatch at step {step}")
        i = step % N
        slot = slots[i]
        old, new = live[slot][1], requests[i][1]
        position = None
        if old == "U":
            pos = records.index(slot)
            position = BINS[min(pos // 100, 3)]
            records[pos] = records[-1]
            records.pop()
        if new == "U":
            records.append(slot)
        live[slot] = requests[i]
        if step >= N:  # latency.cpp first does a full untimed churn pass.
            labels.append((old + "->" + new, position))
    return labels


def distribution(values):
    values.sort()
    n = len(values)
    def rank(per_mille):
        return values[(n * per_mille - 1) // 1000]
    return dict(count=n, p50=rank(500), p95=rank(950), p99=rank(990), p999=rank(999), maximum=values[-1])


def conditional(run, labels, repeats, retests):
    with (run / "processed/latency_summary.csv").open() as stream:
        totals = {(x["phase"], x["arm"]): x for x in csv.DictReader(stream)
                  if x["mode"] == "Churn" and x["workload"] == "MixedBypass" and int(x["n"]) == N}
    result = []
    for phase, prefix, processes in (("formal", "r", repeats), ("retest", "retest", retests)):
        for arm in ARMS:
            types = {k: [] for k in ("P->P", "P->U", "U->P", "U->U")}
            positions = {k: [] for k in BINS}
            for rep in range(1, processes + 1):
                path = run / "raw/latency" / f"{prefix}{rep:02d}_B3Latency__{arm}__Churn__MixedBypass__{N}.csv.gz"
                with gzip.open(path, "rt") as stream:
                    check(next(stream).strip() == "sample,ns", path)
                    for i, (line, (kind, position)) in enumerate(zip(stream, labels, strict=True)):
                        index, ns = map(int, line.split(","))
                        check(index == i and ns >= 0, f"{path} sample {i}")
                        types[kind].append(ns)
                        if position is not None:
                            positions[position].append(ns)
            pooled = distribution([ns for group in types.values() for ns in group])
            check(all(int(totals[phase, arm][k]) == v for k, v in pooled.items()), (phase, arm))
            check(sum(map(len, positions.values())) == len(types["U->P"]) + len(types["U->U"]), arm)
            for dimension, groups in (("return_then_allocate", types), ("zero_based_position", positions)):
                for group, values in groups.items():
                    result.append(dict(phase=phase, arm=arm, workload="MixedBypass", n=N, processes=processes,
                                       dimension=dimension, group=group, unit="wall_ns_per_replacement",
                                       share_pct=f"{100 * len(values) / pooled['count']:.3f}", **distribution(values)))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path, help="Full run after trace export and summarize.py")
    run = parser.parse_args().run
    settings = json.loads((run / "manifest.json").read_text())["settings"]
    retests = json.loads((run / "supplemental_manifest.json").read_text())["repetitions"]
    breakdown, checkpoints = memory(run / "raw", settings["repetitions"])
    labels = replay(run / "raw/request_traces.csv.gz", settings["samples"], checkpoints)
    summary = conditional(run, labels, settings["repetitions"], retests)
    write(run / "processed/memory_breakdown.csv", breakdown)
    write(run / "processed/conditional_latency.csv", summary)
    print(f"Verified {len(checkpoints)} churn snapshots, {len(breakdown)} batches and {len(summary)} strata")


if __name__ == "__main__":
    main()
