# SizeClassAllocator V3 — 页内分配实验

[English](README.md) · [简体中文](README.zh-CN.md)

**哪些访问模式能从页内分配中受益？** 对碎片化后重建的 5 MiB、64 B 节点链表，按创建顺序访问时 V3 为 14.46 ns/节点，V2 为 17.23。随机连链后排名反转。V3 的分配器对象更小，但上游容量和分配释放耗时都可能增加。应用能否获益，取决于访问顺序及遍历次数能否抵消分配成本。

本最终报告记录 2026-12-20 在 CPU 20 上完成的 **v36** 正式结果。全部图表只采用正式矩阵。复现会产生新的测量结果，报告中的原始数字保留作参照。

[实验矩阵](data/matrix.csv) · [速度](data/speed.csv) · [内存](data/memory.csv) · [延迟](data/latency.csv) · [PMU](data/pmu.csv)

## 基线与设计

| Version | Git | Implementation |
|---|---|---|
| V2 · v2.0.0 | `4aa2d718bfb9d0cc97b98392b040a52ee41b4065` | 20 × FixedBlockPool |
| V3 · allocator/v3 | `7a8e7b2c4c059fef1d91036ecdff19d7fc034639` | 20 × PagePool |

用 Git archive 提取 V2 并重新测量。V3 头文件与 HEAD 一致，快照时工作区有未跟踪的实验文件。见[源码摘要](data/versions.json)和 ZIP 的 `source/`，其中保存了六套头文件、最小补丁、工作区差异、测试和共享负载。各版本分别构建，避免头文件冲突。共享编译宏 `ALLOCATOR_VERSION=2` 用于沿用负载接口，实际分配器由各目标的头文件路径决定。

两版共用 20 类分组、64 项 LUT、512 B 大小和 64 B 对齐上限、带大小释放、PMR 适配器及由 vector 管理的非池化 RAII 记录。V2 每类共享空闲链表，每 Chunk 容量为 max(16, floor(4096 / 块大小))。V3 调整 SizeClassAllocator 的池化路径，新增 PoolPage 和 PagePool。本机页头占 64 B，整页按页大小对齐，先复用页内空闲链表，再推进游标。合法块按类别确定掩码定位所属页。分配使用可用链表头页，满页重新可用后尾插。空页保留到 release 或析构。

原始完整归档保存在 `build/benchmarks/v3/MyCppAllocator_V3_Benchmark.zip`（38,249,458 B、600 个文件）。[SHA-256](data/archive.sha256)、[原始清单](data/manifest.json)、[测量源码摘要](data/measurement-source.sha256)和[环境记录](data/environment.txt)标识所发表的数据。Git 保存精选汇总和图表，大体积原始样本、逐进程记录及完整快照保存在本地归档。

## 实验协议与验证

Intel Core i9-14900HX，绑定能效核 CPU 20，cpu_atom 类型 10，该核无 SMT 同胞。L1D 32 KiB，20–23 共享 4 MiB L2，0–31 共享 36 MiB LLC。系统页 4096 B，物理内存 16,356,093,952 B。Arch Linux 6.18.64-1-lts，GCC 16.2.1（默认 C++20）、libstdc++、glibc 2.44、CMake 4.5.1、Ninja 1.13.2、Google Benchmark 1.9.4、perf 7.3.4-1。Release 参数 `-O3 -DNDEBUG -Wall -Wextra -Wpedantic`。调频保持 powersave，允许睿频，全局 SMT 开启。未隔离相邻核心、中断或频率，未修改堆分配参数。

| [Matrix](data/matrix.csv) | Speed | Latency | Tracking |
|---|---:|---:|---:|
| B1 | 184 | 38 | 100 |
| B2 | 112 | 0 | 112 |
| B3 | 0 | 0 | 60 |
| B4 | 66 | 0 | 102 |
| B5a + B5b | 18 + 22 | 0 | 22 |
| Total | 402 | 38 | 396 |

用例数包含具体版本。正式测量前，两版快照在 Debug、Release、ASan + UBSan（开启泄漏检测）下均通过完整 CTest，分别为 107/107 和 113/113。六个程序通过类别、对齐、容量、归属、复用和数据检查。Debug 和 Sanitizer 短轨迹、跨版本校验和及 836 个 Smoke 条目均通过。与 V2 存档对照的 110,592 条请求及槽位记录一致。短轨迹和 Sanitizer 无法排除全部池内子分配错误。

- 串行运行，每轮打乱对照组顺序，组内相邻运行并轮换起始版本。每个计时条件 5 个独立进程，速度进程累计线程 CPU 时间至少 100 ms。自定义驱动使用 `CLOCK_THREAD_CPUTIME_ID` 和 Google Benchmark 编译器屏障。总耗时除以轮数和每轮单位数，吞吐为 10⁹ / 每单位纳秒数。[速度](data/speed.csv)和[比值](data/comparison.csv)分阶段列出中位数、样本标准差、CV（标准差/均值）。加速比为基线中位数除以候选中位数，配对比值按相同轮次计算。
- 正式速度 CV 中位数 0.76%，22/402 超过 5%。[筛选记录](data/selection.json)对 CV >5%、基线/候选比距 1 小于 3%、耗时回退超过 10% 的配对组复测。另对 Cold 缺页、排名反转、状态切换、MixedBypass、大规模碎片遍历及 B5b 碎片场景定向复测。正式、自动、定向速度进程分别为 2,010、1,785、530。两类复测可重叠，各阶段单列，无剔除。全部延迟用例也独立复测。五次进程测量的估计精度有限。
- 计时结束后，单独用 `perf_event_open` 统计用户态。第一组为周期、指令、分支和预测失败。遍历另测退休加载 L1/L3 miss（0x8d1 / 0x20d2）、加载 DTLB 完成页表遍历（0xe08）及通用 LLC-load-misses。内核拒绝通用 L1-dcache-load-misses。通过 perf list 和 Atom 详细探测选择事件。实际循环内各组运行时间均占启用时间的 100%。原始计数乘以启用/运行时间再按单位归一化，缺失标 NA。退休事件、通用 LLC 事件及已完成的页表遍历含义不同。额外六份 perf stat 包含初始化及清理，仅供全进程诊断。

最终验收重新配置并构建当前 V3 工作区的 Debug、Release 和开启泄漏检测的 ASan + UBSan，三套均通过 113/113。原始 ZIP 的 CRC 及清单中 599 个文件的摘要全部通过，归档生产头文件和测试与当前工作区一致。从全部速度重复测量重新计算的中位数与已存汇总一致。正式及定向延迟实验合计 44,000,000 个操作样本和 2,000,000 个空计时样本。

## B1 · 分配与释放

种子 42，mt19937。Fixed64A8 请求 64/8。Uniform 循环使用 8/8、16/16、24/8、32/32、64/64、96/32、256/16 和 512/64。Random8 均匀请求 1–512 B，对齐 8。Skewed 以 80% 总概率选择 17、33、65、73、81、129、257 B 之一，其余均匀，对齐 8。MixedAlignment 均匀选大小和 1–64 的二次幂对齐。MixedBypass 约 10% 为 513/8、4096/16 或 32/128。请求、排列、槽位及辅助记录均提前准备。

每对操作计一次申请及归还，或一次释放再申请。Interleaved 立即归还。Warm 预热一批后连续申请 N 个再全部释放。Cold 每批新建空分配器，计入填充、首次上游申请、增长及归还，排除构造与析构。Churn 保持 N 个活跃槽位，预热一轮后逐次替换。Interleaved 和 Churn 重复固定的 4,096 次操作，N = 16,384 时可能有槽位一直未被替换。批量默认 FIFO，Fixed64A8 和 MixedAlignment 在 N = 4,096 时另测 LIFO 和打乱释放。PMR 调用可能被去虚拟化。

| MixedAlignment · 4,096 | V2 Direct ns/pair | V3 Direct ns/pair | V2 PMR ns/pair | V3 PMR ns/pair |
|---|---:|---:|---:|---:|
| Interleaved | 2.890 | 6.386 | 4.667 | 7.352 |
| Warm | 5.636 | 9.860 | 6.784 | 10.629 |
| Cold | 41.773 | 119.237 | 42.480 | 119.936 |
| Churn | 6.400 | 21.520 | 7.415 | 22.121 |

![Allocation](figures/allocation.png)

全部 92 组正式 B1 匹配条件（184 个含版本的速度 Case）中，V3 的 CPU 耗时中位数均高于 V2。V3 先读取可用头页，再访问页头中的空闲链表或游标。带大小释放通过掩码定位 Page，判断满状态，并更新页内空闲链表及 `used_`。分配也更新 `used_` 并判断满状态。状态转换需要在两条侵入式双向链表间迁移 Page。V2 的类级状态位于 FixedBlockPool 对象内。额外状态访问、依赖加载、更新和分支均可能贡献回退，尚未分别隔离其成本。

Direct Churn 从每秒约 1.56 亿对降至 4,650 万对。同样的逻辑输入下，V3 每对约 107 条指令，V2 约 75 条。Warm 改为随机释放后，V2/V3 升至 6.908/11.244 ns/对。单看这些分配路径，V3 有额外成本。

### 状态切换与独立延迟采样

Stable 和 Flip 每轮都对最后一个 64 B 块执行 4,096 次替换。活跃块为 62 时 V3 始终可用，63 时每对操作重新打开再填满该页，无增长，累计发生 8,192 次链表转换。V2 容量 64，无对应链表。V3 Direct 从 6.006 升至 11.710 ns/对，指令从 97 升至 135 条/对。V2 均约 3.719 ns、70 条指令。该差值同时包含状态和分支变化。

![Transitions](figures/transition.png)

[延迟](data/latency.csv)使用 CLOCK_MONOTONIC、预分配缓冲区，每进程每种操作 100,000 个样本。Cold 和 Warm 分开测申请和释放，其他测整对。每个条件合并五个进程的原始样本，按最近秩计算分位数，无剔除或扣减。两个程序空计时 P50 均为 16 ns。正式及定向两阶段各有 2,200 万个操作样本和 100 万个空计时样本。接近计时器开销的结果难以分辨。

| Direct Churn · ns/pair | P50 | P95 | P99 | P99.9 | Max |
|---|---:|---:|---:|---:|---:|
| MixedAlignment V2 | 28 | 40 | 47 | 54 | 7,044 |
| MixedAlignment V3 | 41 | 67 | 83 | 97 | 26,267 |

![Latency](figures/latency.png)

### Cold 缺页与独立异常

分配器从空容量开始，libc、操作系统、Cache 和 TLB 状态不受保证。MixedAlignment Direct N = 4,096 时，V2 申请 210 个 Chunk，V3 申请 80 个 4 KiB 和 110 个 8 KiB 页，对齐均等于页大小。独立 32 批阶段探针测得申请和释放每批次缺页分别为 128 + 48 与 462 + 103。定向复测为 41.244 和 119.119 ns/对。速度计时区间没有观测到主缺页。写入空闲链表节点可能首次触碰新页。仅凭缺页相关性无法确定堆管理机制。

速度计时区间统计的次缺页约为每批 176.2 与 565.2 次。整页对齐改变上游申请约束，构造内嵌页头时也会触碰每个新页。结合上游堆策略与空闲节点写入，这些因素可能改变首次触碰及物理页复用行为。对齐、页头初始化和上游堆行为各自的贡献尚未隔离。

**MixedBypass Interleaved 异常尚未解释。** Direct 为 653.565/655.458 ns/对（V2/V3），PMR 为 7.167/10.365。定向复测 Direct 为 651.238/656.918。[独立敏感性诊断](data/sensitivity.csv)保持前 4,096 个请求固定，在 100 个新进程中将未用于计时的轨迹和辅助数组规模从 2,048 调至 8,192。Direct 每轮仍约有 174 次次缺页，PMR 接近零。独立逐对采样的 Direct 均值仅为 43/48 ns。两种实验的内存和时钟行为有差异。不能由此推断派发成本或 PMR 普遍更优，具体原因与单次尖峰仍待分析。

## B2 · 应用遍历与局部性

通过 PMR 创建单链表，每步读取后继指针和逻辑 ID 并滚动计算校验和。Node64 的对象总大小为 16 KiB、64 KiB、5 MiB、40 MiB（256、1,024、81,920、655,360 个节点），跨越 L1D、L2 和 LLC。Node128 取 512 和 40,960 个节点。总大小含填充，每次访问只读取节点的一部分。按创建顺序或种子 43 的随机排列连链。两次预热遍历、构建、首次触碰及清理均排除在外，计时内只有遍历、校验和及编译器屏障。各进程遍历轮数见 `processed/speed_processes.csv`。

Fresh 从新分配器开始。Fragmented 先构建 2N 个对象，按确定性排列释放 N 个，保留其余对象，再创建 N 个新对象。Churned 执行 4N 次槽位替换，再按创建 ID 或打乱顺序连接存活节点。自定义节点生成 4N 个槽位索引，STL 复用长度 4,096 的槽位序列。释放选择不依赖地址。容器采用相同的输入键及自然迭代。Vector 只在 Fresh 中预留一次容量，哈希表填充前 reserve。

| Node64 · 5 MiB · ns/node | V2 creation | V3 creation | V2 random | V3 random |
|---|---:|---:|---:|---:|
| Fresh | 3.050 | 3.401 | 16.042 | 17.470 |
| Fragmented | 17.232 | 14.463 | 17.620 | 20.516 |
| Churned | 15.597 | 17.516 | 15.250 | 17.068 |

![Node traversal](figures/traversal.png)

碎片化后按创建顺序遍历 5 MiB 链表，V3 耗时降低 16.1%。40 MiB 时 V3 和 V2 分别为 65.562、95.516 ns/节点，CV 为 7.57%、11.66%，定向复测中位数为 68.976、93.943。随机访问及反复替换后常出现回退。[地址重放](data/locality.csv)每组独立执行一次，按上游地址区间和系统页定位节点，每 64 次连续访问作为一个不重叠窗口，分别按访问顺序和创建顺序记录平均绝对地址差及同区间比例。追踪可能改变堆布局，地址与计时来自不同进程。

![Address locality](figures/address.png)

对碎片化 5 MiB 链表，按创建顺序访问时每个窗口涉及的系统页从 63.457 降至 2.999，每节点完成的 DTLB 页表遍历从 0.221 降至 0.032。随机连链时系统页数为 63.484 和 63.211，页表遍历反而从 0.222 升至 0.608。按页集中分配与这些观测一致，但计数器无法把全部耗时变化归因于某一级存储层次。

![Cache and TLB](figures/misses.png)

Completed DTLB Page Walks 只统计需要执行页表遍历的部分地址转换 miss，其他 miss 可能在更高层 TLB 命中。所报遍历耗时仅对应实际访问循环，容器构建、插入和删除总成本需要单独测量。

| PMR · 65,536 | V2 ns/element | V3 ns/element | Request B / alignment B |
|---|---:|---:|---|
| Fragmented list | 7.314 | 3.412 | 24 / 8 |
| Fragmented map | 17.087 | 19.816 | 48 / 8 |
| Fragmented unordered_map | 7.300 | 3.389 | 24 / 8 + buckets |
| Fresh vector | 1.474 | 1.474 | 524,288 / 8 |

该场景中 list 和 unordered_map 获益。map 按键遍历，访问顺序不同于插入顺序，耗时上升。[请求记录](data/requests.csv)包含预置对象的分配。unordered_map 的两个桶数组分别为 538,456 和 1,092,856 B，均绕过池化。vector 连续缓冲区也绕过池化，仅作对照。节点布局依赖 libstdc++。

![PMR traversal](figures/containers.png)

### Cache Set Conflict · 待验证假设

Node128 使用 128 B 块和 64 B 内嵌页头。Churned/Random、512 个存活节点的依赖式后继指针及值加载出现了稳定的性能回退。

| Node128 · N = 512 · Churned/Random | V2 | V3 |
|---|---:|---:|
| Formal ns/node | 1.491 | 4.922 |
| Automatic retest ns/node | 1.490 | 4.928 |
| Instructions/node | 5.016 | 5.016 |
| Retired L1-miss load uops/node | 0.039 | 2.002 |
| Retired L3-miss load uops/node | 0 | 0 |
| Completed DTLB page walks/node | 0.000004 | 0.000008 |

对应 [速度](data/speed.csv)及 [PMU](data/pmu.csv) 中的 `B2-Churned-Node128-512-Visit-Random` 条目。最终审查重新读取 CPU 20 的 `/sys/devices/system/cpu/cpu20/cache/index0/`，确认 L1D 为 32 KiB、64 B Cache Line、8 路、64 个 Set。

在常规 Set Index 模型下，4096 B 页对齐、64 B Header 及 128 B Stride 给出

```text
addr = 4096k + 64 + 128i
set  = (addr >> 6) & 63
     = (1 + 2i) % 64
```

Block 首条 Cache Line 仅映射到奇数 Set。这些首行可用的理论容量为 32 Set × 8 路 × 64 B = 16 KiB，而完整 L1D 为 32 KiB。实际遍历访问每个节点开头的后继指针和值。512 条不同的首行本身就占 32 KiB。一般而言，当块跨度 S 为 64 B 的整数倍时，周期性 Set 序列包含 `64 / gcd(64, S / 64)` 个不同 Set。有限的 Page Capacity 及硬件实际索引机制会约束分布。

**该假设得到硬件参数与 PMU 观测的支持，因果关系仍待验证。** 集中的 Set 映射可能解释 L1 miss 增长，而指令数、L3 miss 及已完成页表遍历差异很小。后续可通过独立布局实验，让不同 Page 的 Block 起始偏移在 64 B 和 128 B 之间变化。两种偏移在 4 KiB 页中均允许 31 个 128 B Block。在该模型下可利用两种 Set 奇偶性，同时保留 `from_block()` 所需的页大小对齐。本轮没有进行偏移干预或因果验证。

## B3 · 容量与页面占用

每个内存条件独立重放 5 次，字节账目一致。六种负载分别在 256、1,024、4,096、16,384 个存活对象下执行初始分配、随机释放一半、原槽位补齐、八轮 Churn、逐个归还、整体释放。Fixed64A8、MixedAlignment 和 Skewed 在高水位另测保留前 1/32 对象（HighWater）及每 32 个保留一个（LongLived）。ZIP 的 `raw/trace-formal.jsonl` 保留各单元占用。[汇总](data/memory.csv)将非空非满单元按四分位上界分箱，空和满单列。

`current = requested + rounding + idle + header + tail + bypass`

前五项为池化上游存储。请求字节加取整损失即存活块字节，空闲链表位于闲置容量内。非池化独立计账（零大小非池化向上游申请一字节）。利用率为含非池化在内的实际存活请求字节除以当前持有字节，内部碎片率为池化取整损失除以池化存活块字节。零分母记 NA。追踪按上游地址区间确认归属，逐阶段核对累计申请减归还字节。峰值、次数、字节及规格（大小:对齐:次数）分列。静态对象、未经过上游的动态元数据、堆开销和 RSS 均不在此账目内。无法观测的动态开销保持未知。

| Bytes | V2 | V3 |
|---|---:|---:|
| Single pool | 264 | 48 |
| Pool array | 5,280 | 960 |
| SizeClassAllocator | 5,312 | 992 |
| SizeClassResource | 5,320 | 1,000 |
| MixedAlignment · 16,384 requested | 4,173,695 | 4,173,695 |
| Rounding | 375,305 | 375,305 |
| Idle | 31,672 | 28,664 |
| Header | 0 | 46,592 |
| Tail | 0 | 102,528 |
| Upstream | 4,580,672 | 4,726,784 |

![Object size](figures/footprint.png)

历史 V1 分配器实例为 16,928 B，V2 为 5,312 B，V3 为 992 B（相同 x86-64 ABI）。静态节省来自将类级内联 Chunk 描述符替换为 Page List 的头尾指针，V3 的动态元数据则分布于各个页头。内存表中的 `locked` 为非空单元中的闲置块容量，属于 `idle` 的子集，只要其中仍有活跃块，整页回收就无法释放这些容量。

分配器实例缩小 81.3%。N = 16,384 的初始上游利用率从 91.12% 降至 88.30%。闲置块节省的 3,008 B 不足以覆盖 149,120 B 页头和尾部。类别取整损失相同。初次分配涉及 728 页，Churn 后增至 740 页。逐个释放后仍保留 740 页（4,808,704 B），整体 release 后上游持有归零。

![Storage decomposition](figures/composition.png)

| MixedAlignment · partial · V3 | Empty / total | Whole empty B | Idle B inside nonempty pages |
|---|---:|---:|---:|
| Half | 1 / 728 | 8,192 | 2,282,264 |
| LongLived | 370 / 728 | 2,437,120 | 2,080,000 |
| HighWater | 692 / 728 | 4,513,792 | 62,904 |

同样剩 512 个对象，空页占池化上游字节的比例约为 51.6% 和 95.5%。随机保留一半对象时仅一个空页。这是该时点按整页回收的理论上限。V3 单独释放池化块时不归还空页。V2 的空 Chunk 对照和向上游归还的字节都无法预测 RSS 降幅。

![Occupancy](figures/occupancy.png)

## B4 · 页大小策略

两个副本仅改变 page_size_for，页大小同步决定上游对齐、掩码、游标终点和归还参数。V3 在 256 B 及以下使用 4 KiB，其余为 8 KiB。页头 64 B，容量为 floor((页字节 − 64) / 块字节)。见[全部类别](data/capacity.csv)和[增长次数](data/activity.csv)。固定请求对齐为 8，遍历用 64 和 320 B 节点覆盖分界两侧。

| Block B | 4 KiB blocks / tail B | 8 KiB blocks / tail B | V3 blocks |
|---:|---:|---:|---:|
| 8 | 504 / 0 | 1,016 / 0 | 504 |
| 64 | 63 / 0 | 127 / 0 | 63 |
| 256 | 15 / 192 | 31 / 192 | 15 |
| 320 | 12 / 192 | 25 / 128 | 25 |
| 512 | 7 / 448 | 15 / 448 | 15 |

| MixedAlignment · N = 4,096 | K4 | Grouped V3 | K8 |
|---|---:|---:|---:|
| Initial pages | 306 | 190 | 156 |
| Initial upstream B | 1,253,376 | 1,228,800 | 1,277,952 |
| Cold ns/pair | 122.557 | 119.232 | 120.065 |
| Minor faults / cold batch | 580.2 | 565.2 | 577.2 |
| Warm ns/pair | 10.162 | 9.817 | 9.182 |
| Churn ns/pair | 23.483 | 21.518 | 17.892 |
| List transitions / churn pair | 0.886 | 0.647 | 0.553 |

![Page policy](figures/policy.png)

正式实现保留 Grouped 策略，在代表性的 4,096 对象场景中持有较少上游容量，同时为较大类别使用更大的 Page。

该 Churn 下 K8 页数和转换更少，但初始持有字节最多。存活 256 个对象时按表中顺序利用率为 46.1%、44.8%、31.4%。固定类别的页面布局即使相同，编译期常量策略和分组策略仍有差异。Fixed64A8 Warm 下 K4 和 V3 分别为 6.357、7.499 ns/对，单靠页面布局无法解释。Fragmented Node320 的 V3 正式 CV 最高（45.28%，自动复测仍达 23.06%）。其 6.420 ns/节点与 K8 的 6.464 无法可靠区分。

## B5 · 机制消融

`assembly/V3-PagePool.s` 显示生产游标耗尽检查仍有推进前的比较和条件跳转。Unchecked 只删此前置检查，推进后的满页判断仍在。仅通过保证有容量的 PagePool 调用。Interleaved、Warm 和 Churn 优先复用空闲块，实际走游标路径的机会有限。Fixed64A8 Warm 为 7.481 和 7.594 ns/对（自动复测 7.477 和 7.610），约 98.7 和 102.6 条指令。寄存器使用和布局也有差异。没有稳定证据支持删除检查。

| Churn · 4,096 replacements | Tail ns/pair | Head ns/pair | Head changes · tail policy | Head changes · head policy |
|---|---:|---:|---:|---:|
| Fixed64A8 | 22.188 | 20.205 | 1,827 | 8,192 |
| Fixed320A8 | 30.387 | 20.109 | 3,988 | 8,152 |
| MixedAlignment | 21.458 | 28.748 | 1,328 | 5,545 |

Head 仅改变满页恢复可用时的插入位置。预热后独立重放一次，`head_changes` 由填满和重新打开时的头页变化推导，并对照后续实际归属验证。`switches` 比较同类相邻两次分配的所属页，两者可不同。混合 Churn 中后者从 1,325 升至 3,022，198 页中空页分别为 0 和 2。自动复测仍为 21.559 和 28.786 ns/对。固定大小 Churn 下头插更快，尽管头页变化更多。碎片化后按创建顺序遍历 Node64 为 14.857 和 14.913 ns/节点。两种策略各有适用场景。

![Ablation](figures/ablation.png)

V3 保留游标耗尽检查及尾插策略。下一阶段研究 Empty Page Reclamation，本报告的页面占用数据提供 V3 对照基线。

## 结论与复现

V3 以更多页面管理操作换取更小的分配器和更集中的复用。遍历收益取决于空洞形成方式及后续访问顺序，单项指标无法预测应用总耗时。本轮限于单平台和单线程，未验证多核表现、长期 RSS 或通用回收策略。计时、硬件计数和资源追踪独立执行。固定序列反复使用，同一进程内的观测存在相关性。

在记录的本机仓库根目录运行，使用允许绑定 CPU 20 的普通用户。依赖 GCC、CMake、Ninja、Catch2 3、Google Benchmark 的 CMake 配置、Python 3.12+、taskset、binutils、perf，以及包含 NumPy、Matplotlib 的绘图环境。脚本自动查找本机相邻项目的已有构建和绘图虚拟环境或已安装的包。自定义位置可设置 `BENCHMARK_DIR` 和 `PLOT_PYTHON`。不安装依赖、不改系统设置。Atom 原始事件编码限匹配的型号和拓扑，其他平台可能为 NA。

可单独执行 Smoke 或直接执行完整流程，两者都会新建带时间戳的目录。完整流程自动构建所有配置、验证、Smoke、正式测试、复测、诊断、汇总、绘图及验证 ZIP。`--resume` 可续跑二进制未改变的中断实验。实际命令见 `logs/commands.jsonl`，补充诊断命令见 `raw/sensitivity.jsonl`。

```bash
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --finish
```

以下命令重新处理本机已完成的实验，或直接从公开 CSV 重绘。已有完整记录时不重复测量。若 ZIP 已存在，打包脚本另取文件名。只有显式指定 `--publish` 才会向实验目录复制所选的新文件或内容一致的文件。

```bash
bash benchmarks/size_class_allocator/v3/scripts/finish.sh build/benchmarks/v3/results/v36
MPLCONFIGDIR="$PWD/build/benchmarks/v3/tmp/mpl" XDG_CACHE_HOME="$PWD/build/benchmarks/v3/tmp" \
  ../MyCppContainer/build/benchmark-plot-venv/bin/python -B benchmarks/size_class_allocator/v3/scripts/plot.py \
  benchmarks/size_class_allocator/v3 build/benchmarks/v3/redrawn
```

解压后在 `MyCppAllocator_V3_Benchmark/` 内，可重新生成表格和图，或在同一台主机使用归档的源树重新构建实验。重新生成前先核对原始清单。

```bash
python3 -B -c 'import pathlib,hashlib,json; files=json.load(open("manifest.json"))["files"]; assert all(hashlib.sha256(pathlib.Path(f).read_bytes()).hexdigest()==d["sha256"] for f,d in files.items()); print(len(files))'
python3 -B benchmarks/size_class_allocator/v3/scripts/summarize.py .
python3 -B benchmarks/size_class_allocator/v3/scripts/diagnose.py . --read-only
export BENCHMARK_DIR="$HOME/Desktop/MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build"
export PLOT_PYTHON="$HOME/Desktop/MyCppContainer/build/benchmark-plot-venv/bin/python"
MPLCONFIGDIR="$PWD/build/mpl" XDG_CACHE_HOME="$PWD/build/cache" "$PLOT_PYTHON" -B benchmarks/size_class_allocator/v3/scripts/plot.py .
FROZEN="$PWD/source" python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --finish
```

最后两条命令要求所选 Python 已有 Matplotlib、NumPy，重新构建还需可用的 Google Benchmark。[清单](data/inventory.json)统计主流程。ZIP 另含原始 JSONL、gzip 压缩的小端无符号 64 位纳秒样本（分阶段批量样本前半为申请）、汇编、补丁、PMU 探测及逐进程 CSV。100 次敏感性诊断及六次全进程 perf 在 `status.json` 单列。
