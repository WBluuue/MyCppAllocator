# SizeClassAllocator V2 — 分组大小类别研究

[English](README.md) · [简体中文](README.zh-CN.md)

[实验矩阵](data/experiment_matrix.csv) · [速度统计](data/benchmark_summary.csv) · [内存对照](data/memory_comparison.csv) · [延迟统计](data/latency_summary.csv) · [硬件计数器](data/perf_summary.csv)

[内存分解](data/memory_breakdown.csv) · [条件延迟](data/conditional_latency.csv) · [二次分析](scripts/analyze.py) · [绘图](scripts/plot.py)

## 概览

V2 将 64 个固定步长的池减少至 20 个分组池。64 B 以内步长为 8 B，至 128 B 为 16 B，至 256 B 为 32 B，至 512 B 为 64 B。先按对齐要求取整，再查编译期生成的 64 项 `uint8_t` 表。最大池化对齐仍为 64 B。两版共用 FixedBlockPool、容量策略 `max(16,4096/block_size)`、非池化所有权及 PMR 适配器。

主要收益来自减少稀疏类别的重复容量。MixedAlignment 有 256 个存活请求时，追踪的上游占用由 320,016 降为 136,728 B。16,384 个请求时顺序反转，由 4,506,392 增至 4,580,672 B。对象大小从 16,928 降至 5,312 B。热申请归还对的成本总体接近。冷批量与 MixedBypass 尾部存在依赖负载的退化和仍待解释的大幅差异。

| 研究 | 覆盖 | 进程或记录数 |
| --- | --- | ---: |
| B1 mapping | 52 cases | 260 speed + 260 perf |
| B2 memory | 80 conditions | 400 traces, 3,280 snapshots |
| B3 pairs | 114 cases | 570 speed |
| B3 latency | 24 operation series + 2 timers | 130 formal processes |
| B4 lifecycle | 14 cases | 70 speed |
| B5 containers | 60 cases | 300 speed |

正式速度矩阵共有 240 个用例、1,200 个独立进程。自动复测覆盖 125 个用例、625 个进程，针对性复测另覆盖 34 个用例、170 个速度进程和 40 个延迟进程。两种复测的用例可以重合。正式延迟包括 12,000,000 个操作样本与 1,000,000 个空计时样本，加上针对性复测后总计为 15,000,000 和 2,000,000。全部测量组已完成。

## 环境与源码来源

| 项目 | 记录值 |
| --- | --- |
| CPU | Intel Core i9-14900HX, x86-64, 24 cores / 32 threads |
| Affinity | Logical CPU 20, E-core, sibling list 20 |
| Cache on CPU 20 | L1D 32 KiB, L1I 64 KiB, L2 4 MiB shared by 20–23, L3 36 MiB |
| Memory | 16,356,089,856 B RAM; 5,074,178,048 B available at preflight |
| OS | Arch Linux, kernel 6.18.64-1-lts |
| Build | GCC 16.2.1, libstdc++ 20260810, CMake 4.5.1, Ninja 1.13.2, Google Benchmark 1.9.4 |
| Release | `-O3 -DNDEBUG -std=c++20 -Wall -Wextra -Wpedantic` |
| Kernel/power | powersave, SMT enabled globally, Turbo allowed, ASLR 2, perf_event_paranoid 2 |
| Seed / trace length | 42 / 4,096; memory extends to 16,384 |
| Main run | `20261218T123047_272811Z`, 2026-12-18 20:30–20:38 UTC+08 |
| V1 source | `v1.0.0` · `3adf7d28d0d3fba9cb6058dee910f8f78d6d35e1` |
| V2 source | `allocator/v2` · `687a08edd2158a771c1cd6f36e7853d4ac87469d` |

初始工作区干净。测量时新增 V2 实验代码尚未跟踪，已跟踪的暂存及未暂存差异均为空。独立二进制分别包含隔离的 V1、V2 快照，两个提交之间的生产差异仅在映射头文件。本报告所有 V1 数值均由当前 Harness 在 CPU 20 上重新测量。CPU 2 的历史 V1 数据仍为独立研究。[源码清单](data/measurement-source.sha256) · [运行来源](data/manifest.json) · [环境](data/environment.txt)

## 工作负载与测量方法

归还时使用原始大小和对齐。实验复用 V1 的请求记录、申请封装、计时辅助及冷热循环。随机分布和位置用 mt19937(42) 在计时前生成。分别使用两版测量头文件导出公共轨迹、槽位索引及容器 Key，共 197,760 行，逐字节一致。

| 负载 | 定义（大小/对齐，单位 B） |
| --- | --- |
| Fixed64A8 | 64/8 |
| Uniform | 8/8, 16/16, 24/8, 32/32, 64/64, 96/32, 256/16, 512/64 |
| Sequential / Shuffled | 大小 1–512、对齐 8，递增或对同一多重集洗牌 |
| Random8 | 大小 1–512 均匀抽样，对齐 8 |
| Skewed | 80% 在 17,33,65,73,81,129,257 中均匀抽样，20% 均匀抽取 1–512，对齐 8 |
| MixedAlignment | 大小 1–512 均匀抽样，对齐随机取 1,2,4,8,16,32,64 |
| MixedBypass | 期望 90% MixedAlignment；10% 随机取 513/8,4096/16,32/128 |

每个速度用例在一个独立进程内运行一次，共五次重复，最小校准目标 0.1 s，单线程 Release，每轮随机调整用例顺序。Case ID 标识组别、对照臂、模式、轨迹和 N。Google Benchmark 输出 iteration、CPU/墙钟时间、单位数量及计数器。每次重复的时间已按迭代归一化，再除以 units 一次。吞吐为 1e9 除以每单位 CPU ns，再跨重复汇总。B4 使用每个进程内部墙钟事件区间的均值，外层 CPU 与墙钟时间包含准备过程。[全量统计](data/benchmark_summary.csv) 保留中位数、均值、样本标准差、CV 与极值。[加速比](data/comparison_summary.csv) 为基线中位耗时除以候选中位耗时，大于 1 表示候选更快。

自动复测选择 CV 大于 5%、成对中位耗时比与 1 的绝对差小于 3%，或候选比基线慢超过 10% 的用例。B1 将 LUT 与其余三种算法对照，B3–B5 对照 V2 和 V1。针对性复测使用原二进制复查冷批量、大批量、生命周期异常和 MixedBypass 尾部。不同 phase 独立保留主矩阵。

### 正确性

| 配置 | V1 CTest | V2 CTest | 实验验证 |
| --- | ---: | ---: | --- |
| Debug | 106/106 | 107/107 | Pass |
| ASan + UBSan | 106/106 | 107/107 | Pass |
| Release | 106/106 | 107/107 | Pass |

独立线性参考映射对每种算法检查 64 个对齐输入及 33,088 个完整路径输入（0–512 共 513 个大小 × 64 种合法二次幂对齐，加上每种对齐的四个超大输入）。V2 三种实现使用同一独立 20 类参考。每种构建配置均试跑全部注册速度用例。实验验证对齐、存活地址范围不重叠、载荷完整性、匹配申请归还、Churn、Chunk 账目及上游归还。日志中未发现 Sanitizer 诊断。

## B1 — Index 映射

Pure 输入为 512 以内的正 8 B 倍数。Full 接收原始大小和对齐，超范围返回对应版本的 Sentinel，零大小规范化。Full MixedBypass 另包含零大小及 size_t 最大值。运行时输入数组和 Google Benchmark 屏障保护输入读取及结果观测。耗时包含遍历 4,096 项轨迹。[映射源码](mapping.hpp)

| 口径 | 轨迹（CPU ns/次映射） | V1 Arithmetic | V2 Piecewise | V2 Bitwise | V2 LUT |
| --- | --- | ---: | ---: | ---: | ---: |
| Pure | Fixed64A8 | 0.552 | 0.552 | 1.041 | 0.552 |
| Pure | Sequential | 0.552 | 0.950 | 1.848 | 0.552 |
| Pure | Shuffled | 0.552 | 1.019 | 1.716 | 0.552 |
| Pure | Random8 | 0.552 | 1.028 | 1.710 | 0.552 |
| Pure | Skewed | 0.552 | 1.203 | 1.481 | 0.552 |
| Pure | MixedAlignment | 0.552 | 1.001 | 1.704 | 0.552 |
| Full | Fixed64A8 | 1.422 | 1.318 | 1.347 | 1.297 |
| Full | Sequential | 1.420 | 2.073 | 2.153 | 1.296 |
| Full | Shuffled | 1.420 | 2.081 | 2.195 | 1.297 |
| Full | Random8 | 1.420 | 2.078 | 2.210 | 1.297 |
| Full | Skewed | 1.420 | 2.105 | 2.108 | 1.297 |
| Full | MixedAlignment | 1.420 | 2.062 | 2.200 | 1.296 |
| Full | MixedBypass | 1.350 | 1.907 | 1.971 | 1.243 |

LUT 在 Pure 中与算术映射吞吐相当，在变化输入中取得三种 V2 方法的最低中位耗时。Full Random8 由 1.420 降至 1.297 ns/次映射。Pure Random8 两版均约 0.552 ns，复测一致。分段与 Bitwise 在变化输入中成本更高。V1 与 V2 的类别集合不同，三种 V2 方法的映射语义完全一致。

![Mapping throughput and hardware counters](figures/B1_mapping.png)

### 硬件计数器与汇编

独立 perf stat 进程执行同一内联循环，精确为 16,384 轮 × 4,096 个请求 = 67,108,864 次映射。用户态计数包含进程准备和循环指令，未扣除开销。选用混合架构的 cpu_atom PMU。全部 1,560 条事件记录均有效且运行时间比例至少 90%，每项五个进程。下表为 Random8 的逐次计数除以操作数后取中位数。

| Scope | Method | cycles/op | instructions/op | branches/op | branch misses/op | cache refs/op | cache misses/op |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Pure | V1Arithmetic | 2.126 | 6.051 | 1.010 | 0.00050 | 0.00026 | 0.00006 |
| Pure | V2Piecewise | 4.610 | 14.644 | 3.133 | 0.01383 | 0.00026 | 0.00004 |
| Pure | V2Bitwise | 7.033 | 14.139 | 2.010 | 0.01575 | 0.00027 | 0.00005 |
| Pure | V2LUT | 1.803 | 6.052 | 1.010 | 0.00050 | 0.00026 | 0.00004 |
| Full | V1Arithmetic | 5.837 | 20.050 | 3.009 | 0.00049 | 0.00028 | 0.00005 |
| Full | V2Piecewise | 8.804 | 30.252 | 5.003 | 0.01624 | 0.00027 | 0.00005 |
| Full | V2Bitwise | 8.970 | 28.138 | 4.010 | 0.01060 | 0.00027 | 0.00005 |
| Full | V2LUT | 5.331 | 20.050 | 3.009 | 0.00050 | 0.00028 | 0.00005 |

[GCC 标量汇编](data/mapping_scalar.s) 展示典型编译路径。Arithmetic 使用 `shr` 加减法或 LEA；LUT 使用移位索引和 `movzbl` 读取字节；Piecewise 使用区间比较、跳转、固定移位及上界条件移动；Bitwise 使用 `bsrq` 计算位宽、可变移位和条件选择。Full 增加范围判断、条件规范化及掩码取整。编译器可能对内联循环作不同优化。独立 perf 循环与计时实验的校准和频率历史不同，微小 Cache 计数无法建立分配器级局部性的因果结论。

Full Random8 中，Bitwise 每次映射的分支预测失败少于 Piecewise（0.01060 对 0.01624），实际耗时却更长。位扫描的结果还要参与移位量计算。64 B 热表用一次按索引取字节替代这段计算或多次区间判断，每次约有 20 条指令退役，另两种分组实现约 28–30 条。Arithmetic 与 LUT 的指令数和分支计数接近，现有计数器不足以将两者的剩余差距归因到某条指令。相邻输入独立，处理器可以重叠执行。CPU ns/mapping 衡量循环吞吐，连续依赖上一次结果的查表链可能有不同延迟。

## B2 — 内存效率

独立非计时 Tracker 统计上游申请并核对大小、对齐、释放及 release 后零余额。Batch 记录空、满载、归还一半、全部逐个归还及整体释放。Churn 对 MixedAlignment 和 MixedBypass 的 N=256、4,096 另每 256 次替换采样至 8,192 次。每版矩阵在五个独立进程中重复，同版各快照完全一致。

- Requested Live Bytes 为原始请求大小之和。Live Block Bytes 为映射后池化 Stride 与规范化非池化大小之和，后者用 max(1,bytes)。碎片率 = (Live Block − Requested) / Live Block；利用率 = Requested / Outstanding Upstream Bytes。分母为零时记 N/A。
- Active Pools 统计自构造或 release 后已申请 Chunk 的类别，包含归还完但仍保留容量的类别。Live Classes 统计当前存活池化对象所在类别。Chunk Count 为上游当前记录数减存活非池化申请数。满载时独立按各类占用和容量核验 Chunk 次数及字节。
- FixedBlockPool 保持 264 B。SizeClassAllocator 由 16,928 B 变为 5,312 B，节省对象存储 11,616 B（68.6%）。SmallVector/vector 未经过上游的动态元数据未测量，上游统计不含静态对象、堆管理头及 RSS。

### 满载批量对照

存储单位为 B，箭头表示 V1 → V2。

| Trace | N | Requested B | Outstanding B | Active pools | Chunks | Fragmentation | Utilization |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Fixed64A8 | 256 | 16,384 | 16,384 → 16,384 | 1 → 1 | 4 → 4 | 0.00% → 0.00% | 100.00% → 100.00% |
| Fixed64A8 | 16,384 | 1,048,576 | 1,048,576 → 1,048,576 | 1 → 1 | 256 → 256 | 0.00% → 0.00% | 100.00% → 100.00% |
| Uniform | 256 | 32,256 | 49,072 → 49,072 | 8 → 8 | 10 → 10 | 0.00% → 0.00% | 65.73% → 65.73% |
| Uniform | 16,384 | 2,064,384 | 2,069,232 → 2,069,232 | 8 → 8 | 378 → 378 | 0.00% → 0.00% | 99.77% → 99.77% |
| Random8 | 256 | 63,515 | 328,008 → 123,480 | 64 → 20 | 64 → 25 | 1.30% → 7.28% | 19.36% → 51.44% |
| Random8 | 16,384 | 4,183,918 | 4,409,376 → 4,580,848 | 64 → 20 | 812 → 803 | 1.35% → 7.58% | 94.89% → 91.34% |
| Skewed | 256 | 33,071 | 195,864 → 89,600 | 39 → 15 | 40 → 19 | 4.53% → 13.37% | 16.88% → 36.91% |
| Skewed | 16,384 | 2,062,384 | 2,332,312 → 2,450,216 | 64 → 20 | 507 → 508 | 4.76% → 14.09% | 88.43% → 84.17% |
| MixedAlignment | 256 | 64,214 | 320,016 → 136,728 | 62 → 20 | 62 → 27 | 3.64% → 8.67% | 20.07% → 46.96% |
| MixedAlignment | 16,384 | 4,173,695 | 4,506,392 → 4,580,672 | 64 → 20 | 822 → 804 | 3.70% → 8.25% | 92.62% → 91.12% |
| MixedBypass | 256 | 91,035 | 351,469 → 155,877 | 62 → 20 | 62 → 25 | 2.30% → 5.45% | 25.90% → 58.40% |
| MixedBypass | 16,384 | 6,397,800 | 6,700,232 → 6,783,176 | 64 → 20 | 746 → 732 | 2.20% → 5.05% | 95.49% → 94.32% |

![Memory utilization across live counts](figures/B2_utilization.png)

![Internal fragmentation across live counts](figures/B2_fragmentation.png)

Fixed64A8 和 Uniform 对照使用完全匹配的类别，所有规模的上游字节一致。Random8、Skewed、MixedAlignment、MixedBypass 在 N=4,096 及之前均由 V2 占优，到 N=16,384 时均由 V1 占优。活跃池减少降低了初始 Chunk 的闲置容量。占用升高后，额外取整损失逐渐占主导。Skewed 的相对碎片率最高，其多个热点大小刚超过类别边界。

### MixedAlignment 规模扫描

| N | Requested B | V1 live block B | V2 live block B | V1 upstream B | V2 upstream B | Utilization |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 16 | 3,898 | 4,016 | 4,064 | 73,776 | 55,088 | 5.28% → 7.08% |
| 64 | 15,339 | 15,944 | 16,568 | 189,392 | 87,640 | 8.10% → 17.50% |
| 256 | 64,214 | 66,640 | 70,312 | 320,016 | 136,728 | 20.07% → 46.96% |
| 1,024 | 258,947 | 268,672 | 282,144 | 431,304 | 335,960 | 60.04% → 77.08% |
| 4,096 | 1,046,298 | 1,086,232 | 1,139,136 | 1,247,968 | 1,190,856 | 83.84% → 87.86% |
| 16,384 | 4,173,695 | 4,334,280 | 4,549,000 | 4,506,392 | 4,580,672 | 92.62% → 91.12% |

256 个存活请求时，活跃类别从 62 降到 20，Chunk 从 62 降到 27，上游字节减少 57.27%。N=16,384 时 Chunk 数仍由 822 减至 804，但上游字节增加 1.65%。各类的物理 Stride 和 Chunk 容量不同，仅凭 Chunk 数无法预测占用。静态元数据节省可以与用户存储容量增加同时发生。

![Pool count and tracked capacity](figures/B2_capacity.png)

### 上游字节分解

满载时，**上游占用 = 存活请求字节 + 内部碎片 + 闲置 Chunk 容量**。内部碎片等于存活块字节减去请求字节，闲置容量等于 Chunk 字节减去存活池化块字节。MixedAlignment 全部池化。[72 行满载记录](data/memory_breakdown.csv) 对含旁路的负载也只计算一次规范化后的非池化块。统计排除分配器实例、未经上游的动态元数据和底层堆管理成本。下表单位均为 B。

| N | Version | Requested B | Fragmentation B | Unused chunk B | Upstream B |
| ---: | --- | ---: | ---: | ---: | ---: |
| 256 | V1 | 64,214 | 2,426 | 253,376 | 320,016 |
| 256 | V2 | 64,214 | 6,098 | 66,416 | 136,728 |
| 16,384 | V1 | 4,173,695 | 160,585 | 172,112 | 4,506,392 |
| 16,384 | V2 | 4,173,695 | 375,305 | 31,672 | 4,580,672 |

![MixedAlignment full batches and excess capacity in separate scales](figures/B2_breakdown.png)

N=256 时，分组节省 186,960 B 闲置容量，仅多花 3,672 B 用于取整，净省 183,288 B。N=16,384 时，闲置容量仍少 140,440 B，但额外取整达到 214,720 B，V2 反而多用 74,280 B。两种损耗的变化方向相反。采样点只表明该轨迹在 4,096 与 16,384 之间出现反转，无法确定通用临界值。

### 稳态内存

下表为 8,192 次替换后最终存活状态。峰值覆盖截至该点的整个轨迹。累计上游申请次数和逐个归还后的保留状态见数据表。全部 400 条轨迹最终归还所有被追踪存储。

| Trace | N | Requested B | Outstanding B | Peak B | Chunks | Utilization |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| MixedAlignment | 256 | 62,935 | 354,632 → 157,144 | 354,632 → 157,144 | 68 → 31 | 17.75% → 40.05% |
| MixedAlignment | 4,096 | 1,047,380 | 1,360,552 → 1,240,808 | 1,360,552 → 1,240,808 | 248 → 219 | 76.98% → 84.41% |
| MixedBypass | 256 | 101,976 | 393,303 → 206,055 | 417,847 → 230,599 | 67 → 31 | 25.93% → 49.49% |
| MixedBypass | 4,096 | 1,587,661 | 1,909,664 → 1,767,744 | 1,958,752 → 1,816,832 | 229 → 197 | 83.14% → 89.81% |

## B3 — 申请与归还

Direct 直接调用 SizeClassAllocator。PMR、StdPool、NewDelete 使用 memory_resource 引用。StdPool 采用默认配置（每 Chunk 最大 16,384 块、最大池化块 4,096 B），可能池化 V1/V2 绕过池的请求。上游为 new_delete_resource。Interleaved 计即取即还，Batch Warm 预热后计 N 个申请及 FIFO 归还，Cold 排除分配器构造析构，计初次 Chunk 申请与逐个归还，Churn 预跑后替换选定存活槽。Interleaved/Churn 每轮 4,096 对，批量为 N 对。调用方不读写用户载荷，池化归还会写入空闲链表指针。

| Mode | Trace | N | V1 Direct | V2 Direct | V1 PMR | V2 PMR | StdPool | NewDelete |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Interleaved | Fixed64A8 | 4,096 | 3.92 | 3.92 | 5.14 | 5.14 | 20.28 | 11.51 |
| Interleaved | MixedAlignment | 4,096 | 3.92 | 3.92 | 5.15 | 5.14 | 32.46 | 12.89 |
| Interleaved | Random8 | 4,096 | 3.92 | 3.92 | 5.14 | 5.14 | 32.02 | 10.40 |
| Interleaved | Skewed | 4,096 | 3.93 | 3.92 | 5.14 | 5.14 | 29.77 | 11.09 |
| Cold | Fixed64A8 | 4,096 | 12.47 | 9.31 | 12.50 | 9.36 | 26.45 | 32.95 |
| Cold | MixedAlignment | 256 | 129.55 | 19.13 | 132.79 | 19.13 | 31.52 | 16.87 |
| Cold | MixedAlignment | 4,096 | 11.09 | 42.41 | 11.13 | 42.43 | 59.52 | 47.56 |
| Cold | Skewed | 1,024 | 51.66 | 8.85 | 50.65 | 8.83 | 39.14 | 31.96 |
| Batch | MixedAlignment | 4,096 | 9.95 | 6.12 | 6.74 | 6.36 | 45.77 | 46.72 |
| Churn | MixedAlignment | 256 | 5.08 | 5.11 | 6.21 | 6.32 | 48.49 | 18.14 |
| Churn | MixedAlignment | 4,096 | 6.94 | 6.85 | 8.05 | 8.01 | 56.07 | 23.86 |
| Churn | MixedBypass | 4,096 | 22.29 | 22.44 | 24.46 | 24.08 | 58.68 | 25.81 |

数值为 CPU ns/pair 中位数，pairs/s 吞吐见统计文件。热 Direct MixedAlignment 为 3.919 对 3.923 ns/pair，PMR 为 5.150 对 5.137 ns/pair。两条热路径均基本持平。B1 的查表优势在这里没有形成可分辨的分配器吞吐优势。PMR 可能被去虚拟化。Cold MixedAlignment 在 256 时有很大优势，在 4,096 时却大幅落后。V1 Direct Warm Batch 4,096 亦出现较高 CV。

![Allocation and return performance](figures/B3_allocation.png)

针对性复测重现了冷批量反转与 Skewed 差异，热批量差距明显缩小。相同请求前缀、独立进程重复和精确内存账目确定了观测条件，堆复用、地址布局、CPU 状态和 Google Benchmark 的 Pause/Resume 边界仍可能影响结果，尚未确定具体原因。Cold 描述分配器容量，反复构造的冷分配器仍可能复用上游堆状态。

| Mode | Trace | N | Formal V1 Direct | Formal V2 Direct | Targeted V1 Direct | Targeted V2 Direct |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Cold | MixedAlignment | 256 | 129.55 | 19.13 | 130.16 | 19.21 |
| Cold | MixedAlignment | 4,096 | 11.09 | 42.41 | 11.32 | 42.32 |
| Cold | Skewed | 1,024 | 51.66 | 8.85 | 52.03 | 8.84 |
| Batch | MixedAlignment | 4,096 | 9.95 | 6.12 | 6.49 | 6.29 |

![Independent retests of exceptional gaps](figures/sensitivity.png)

### Cold 批量与独立诊断

Cold 每轮暂停计时并构造全新空分配器。计时覆盖连续 N 次申请（含首次获取 Chunk 与扩容），再按 FIFO 归还 N 次。析构前再次暂停计时。上游分配器、glibc 堆、OS、Cache 和 TLB 都可能保留前几轮的状态。上表为 Intel 原机的 CPU ns/pair。

**以下外部记录由项目维护者提供。** ChatGPT 在另一台 AMD EPYC 9V74、GCC 14.2、glibc 2.41 环境下，用归档头文件和相同 MixedAlignment 轨迹独立诊断。每组 5 个独立进程，每进程预热 20 批、测量 400 批，计时和缺页统计分开执行。下表保留外部记录提供的每批数值。提供的记录未附原探针与原始日志，这些观测与 Intel 正式测量及 CSV 汇总分开保存。

| Version | N | Default µs/batch | Minor faults/batch | Heap growth KiB/batch | 16 MiB threshold µs/batch | Minor faults/batch at 16 MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| V1 | 256 | 33.16 | 41 | 268 | 2.66 | 0 |
| V2 | 256 | 4.79 | 2 | 132 | 2.23 | 0 |
| V1 | 4,096 | 43.04 | 3.8 | 132.79 | 37.21 | 0 |
| V2 | 4,096 | 198.33 | 177 | 796 | 31.34 | 0 |

默认策略 N=4,096 时，申请与归还阶段的次缺页分别为 V1 的 3/0.8 次、V2 的 127/50 次。Bump Pointer 只推进指针，不触碰返回的用户存储。归还时写入侵入式链表的 `FreeNode` 可能是匿名页首次写入，因此归还阶段也可能触发次缺页。

外部探针使用 `glibc.malloc.trim_threshold=16777216` 后，堆扩展、收缩和次缺页均降为零，大幅性能反转也消失。这为 EPYC 环境中堆回收和首次触页的影响提供了较强证据。触发反转的具体堆布局与释放顺序仍未知。由于本地缺少 `cold_probe.py`，未在 Intel 原机验证同一机制。原机系统与分配器配置保持不变。

### 独立操作延迟

每个时钟样本使用 steady_clock 与编译器屏障，计时前准备输入、槽位索引和采样缓冲。每个正式序列由五个进程各 100,000 个样本合成经验分布，同时保留逐进程分位数与 CV。最近秩法取排序后第 ceil(p × N) 项，最大值保留全部尖峰。两版空计时 P50 都为 16 ns，未扣除开销。下表为 4,096 个存活对象的 MixedBypass Churn，单位为墙钟 ns/次替换。主矩阵和针对性复测各序列均为 500,000 样本。

| Arm | P50 | P95 | P99 | P99.9 | Max | Retest P50/P99/P99.9 | Retest max |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| V1Direct | 28 | 146 | 221 | 268 | 10,207 | 28 / 221 / 269 | 9,646 |
| V2Direct | 26 | 164 | 255 | 305 | 28,638 | 26 / 256 / 307 | 114,811 |
| V1PMR | 28 | 146 | 209 | 257 | 51,705 | 28 / 209 / 257 | 50,248 |
| V2PMR | 26 | 133 | 196 | 245 | 22,831 | 26 / 196 / 245 | 17,965 |
| StdPool | 74 | 98 | 108 | 121 | 48,426 | 74 / 107 / 119 | 596,031 |
| NewDelete | 33 | 73 | 158 | 233 | 41,233 | 33 / 158 / 232 | 26,080 |

Direct V2 典型耗时较低（26 对 28 ns），P99 较高（255 对 221 ns）；PMR V2 在相同逻辑轨迹中的 P99 由 209 改善至 196 ns。复测仍呈现同样顺序。StdPool 的 P50 为 74 ns，明显较高，P99 为 108 ns，明显较低。其正式 P99.9 跨进程 CV 为 19.3%，针对性复测 P99.9 为 119 ns，最大值 596,031 ns。这些结果确定了所测路径的分布差异，尖峰原因尚未确认。接近 16 ns 空计时成本的小差异需谨慎解读。

![Latency CCDF and percentiles](figures/B3_latency.png)

### 按操作类型与搜索位置拆解 MixedBypass

[回放脚本](scripts/analyze.py) · [六种对照及两个阶段](data/conditional_latency.csv) · [采样程序](latency.cpp)

P 表示大小不超过 512 B 且对齐不超过 64 B，U 表示绕过池。箭头表示**释放旧对象 → 申请新对象**。每个进程按请求顺序填入 0–4,095 号槽位，先预热替换 4,096 次。保留此时状态，样本 0 从请求和槽位序列的第 0 项开始。两条序列每 4,096 步循环，最后一轮截到样本 99,999。槽位会重复出现，因此转移占比不必符合独立抽样的比例。

每次归还 U，在非池化向量中查找其槽位，先记录从零开始的位置，再用末项填空并弹出末项。仅当新请求为 U 时追加记录。用槽号标识当前存活的指针，可在计时结束后推导搜索顺序。回放至第 8,192 步的 33 个检查点，与 B2 独立记录的存活请求字节、U 数量和 U 请求字节全部一致。预热结束时有 428 条存活 U 记录。

每阶段、每个对照由 5 个进程贡献 500,000 个样本。下表按**正式 / 针对性复测**并列完整替换的墙钟 ns，在组内取最近秩，保留时钟开销。占比分母均为全部替换。重新合并各组后，12 条序列的无条件分位数与最大值均与原统计一致。

| Return → allocation | Count per arm and phase | Share | V1 Direct P99 (ns) | V2 Direct P99 (ns) | StdPool P99 (ns) |
| --- | ---: | ---: | ---: | ---: | ---: |
| P → P | 417,335 | 83.467% | 35 / 35 | 36 / 36 | 108 / 107 |
| P → U | 31,390 | 6.278% | 105 / 104 | 100 / 102 | 107 / 106 |
| U → P | 31,385 | 6.277% | 249 / 249 | 287 / 287 | 105 / 105 |
| U → U | 19,890 | 3.978% | 281 / 281 | 322 / 323 | 92 / 93 |

![MixedBypass P99 by return and allocation type](figures/B3_transitions.png)

| Inferred index | Count per arm and phase | V1 Direct P50 (ns) | V2 Direct P50 (ns) | StdPool P50 (ns) |
| --- | ---: | ---: | ---: | ---: |
| 0–99 | 12,935 | 76 / 76 | 81 / 81 | 73 / 73 |
| 100–199 | 11,325 | 119 / 119 | 132 / 133 | 73 / 73 |
| 200–299 | 13,645 | 158 / 158 | 180 / 180 | 73 / 73 |
| 300+ | 13,370 | 212 / 212 | 245 / 246 | 73 / 73 |

![MixedBypass conditional P50 by inferred record position](figures/B3_search.png)

每个对照中，归还 U 的替换有 51,275 次（10.255%）。即使下一次申请走池化路径，这类操作的 Direct 条件 P99 仍明显偏高。两个版本均呈现记录越靠后、中位耗时越高的关系。StdPool 在相同逻辑操作上始终为 73 ns。其分组标签仅表示按 MyCppAllocator 规则推导的旁路类型和位置，StdPool 有自己的池化策略。

`large_blocks_` 最多线性比较 N 次，找到后常数时间删除。搜索位置与替换耗时显著相关，非池化查找值得列为后续优化候选。计时也包含向上游归还内存和获取新块，无法据此分离每次比较的成本或解释所有尖峰。最后一组中，正式 V2 PMR P50 为 187 ns，V2 Direct 为 245 ns，推导出的索引相同。两种 API 差距的原因仍待验证。

## B4 — 构造、析构与释放

Construct 测空分配器原地构造，Destroy 测准备完成的 optional reset，Release 测准备完成的对象 release()。填充、单独 Release 后的清理以及被测事件外的构造均排除。Uniform 256 和 MixedAlignment 4096 使用相同请求。AllClasses 按各版原生类别大小各申请一块，V1 为 64 个请求、V2 为 20 个，属于不同容量状态条件。下表为各进程事件均值的中位数，单位为墙钟 ns/事件。

| Mode | Workload | N (V1 / V2 if different) | Formal V1 | Formal V2 | Targeted V1 | Targeted V2 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Construct | Empty | 0 | 165.95 | 72.24 | 165.92 | 71.29 |
| Destroy | Empty | 0 | 64.44 | 24.31 | 64.99 | 24.62 |
| Release | Empty | 0 | 76.82 | 28.89 | 76.42 | 29.17 |
| Release | Uniform | 256 | 209.96 | 164.96 | 214.47 | 160.34 |
| Release | MixedAlignment | 4096 | 7360.98 | 3584.08 | 7308.26 | 3579.44 |
| Release | AllClasses | 64 / 20 | 5745.65 | 332.25 | 5818.84 | 339.90 |
| Destroy | AllClasses | 64 / 20 | 72913.88 | 280.36 | 71284.12 | 272.01 |

较小的预构造元数据与空构造、空 release 耗时下降一致。相同 MixedAlignment 4,096 请求下，release 由 7,361 降至 3,584 ns。V1 原生全部类别析构异常缓慢，约 72.9 µs，V2 约 0.280 µs。针对性独立进程重现（71.3 对 0.272 µs）。请求数为 64 对 20。V1 的 Destroy 与 Release 耗时差也很大，尚无法分离底层申请历史或堆实现开销，不能据此认定普遍存在 260 倍析构加速。

![Lifecycle timings](figures/B4_lifecycle.png)

## B5 — PMR 容器

各对照使用相同 std::pmr 类型： `vector<int>`、`list<int>`、`unordered_map<int,int>`、`string`。整数 Key 用种子 42 洗牌。新容器计入构造、元素操作、申请、归还及析构。Reserve 包含 reserve 调用。Reuse 在 clear/fill 周期间保留 vector 存储。List Churn 做 N 次头删尾插，Map Churn 删除并重新插入 N 个 Key。独立前端探针核对内容、申请次数与桶状态，并预热 Resource。端到端耗时包含容器操作。

| Container | Mode | N | V1 PMR | V2 PMR | StdPool | NewDelete | V2 calls |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Vector | Push | 128 | 304.46 | 312.31 | 302.02 | 211.98 | 8.0 |
| Vector | Reserve | 128 | 115.71 | 116.65 | 141.93 | 122.84 | 1.0 |
| Vector | Push | 1,024 | 1014.17 | 1028.94 | 1135.76 | 1025.65 | 11.0 |
| Vector | Reserve | 1,024 | 815.71 | 801.13 | 790.34 | 791.42 | 1.0 |
| Vector | Reuse | 1,024 | 762.18 | 764.06 | 763.43 | 763.48 | 0.0 |
| List | Build | 1,024 | 6861.80 | 7058.94 | 25773.50 | 26635.08 | 1024.0 |
| List | Churn | 1,024 | 8063.10 | 7926.20 | 31613.51 | 14334.06 | 1024.0 |
| Map | Build | 1,024 | 16754.81 | 16587.99 | 34397.93 | 39434.02 | 1031.0 |
| Map | Reserve | 1,024 | 12358.41 | 12530.80 | 28597.07 | 31881.30 | 1025.0 |
| Map | Churn | 1,024 | 15406.23 | 18700.86 | 38736.44 | 20294.02 | 1024.0 |
| String | Assign | 8 | 25.95 | 25.92 | 25.96 | 25.93 | 0.0 |
| String | Assign | 32 | 32.99 | 33.37 | 49.83 | 39.39 | 1.0 |
| String | Assign | 80 | 33.50 | 33.92 | 50.81 | 40.59 | 1.0 |
| String | Assign | 1,024 | 50.66 | 55.79 | 54.73 | 44.24 | 1.0 |
| String | Append | 1,024 | 968.40 | 966.73 | 1030.41 | 985.13 | 7.0 |

数值为 CPU ns/完整负载。各负载的前端申请次数在四个对照间一致。空串容量为 15 B，8 B 字符串零申请，32 B、80 B 对 V1/V2 各发出一次池化请求，1,024 B 赋值绕过两版的池。Vector Reuse 在稳态无新动态申请。Map Build 和 Reserve 分别申请 1,031、1,025 次，max_load_factor=1 时最终桶数为 1,109、1,031。Churn 保持 1,109 桶。探针记录起末桶数差异，包含 reserve 的影响。

两版多数容器中位耗时接近。V2 Map Churn 1,024 在主矩阵中更慢（18,701 对 15,406 ns），复测差距缩小（15,838 对 15,165 ns）。Vector Push 128 和长字符串赋值在自动复测中仍显示 V2 更慢。长字符串使用两版相同的非池化所有权算法，因此差距不能单独归因于类别分组。本机小块和固定节点场景仍有利于专用池。

![PMR container workload performance](figures/B5_containers.png)

## 局限与结论

- 正式矩阵使用单个 E-core，没有 SMT 兄弟线程，但共享 L2 和系统资源。保留 governor、Turbo、ASLR，绑核不能排除全部干扰。历史 V1 使用不同核心。
- 42 个正式速度用例 CV 超过 5%，自动复测中仍有 32 个，针对性复测中仍有 2 个超过 5%。低 CV 无法排除系统性偏差。冷批量及原生全类别析构差距在此 Harness 下复现，但原机上的原因仍未确认。明确保留各计时和计数范围，未验证任何单个尖峰的成因。
- 上游统计覆盖经过 Resource 的 Chunk 和非池化块，未涵盖外部元数据、进程 RSS 或 OS 归还行为。类别数和静态字节无法测量全部内存。PMR 可能去虚拟化，标准库行为依赖具体实现。
- 映射计数器覆盖固定合成循环与进程启动，硬件 Cache 事件语义及进程状态限制归因。B1 的热表结果无法保证端到端吞吐普遍提升。

V2 建立了可复现的时间空间权衡基线。分组缩减对象元数据，改善所测稀疏工作集的容量利用率。在更大存活规模下，取整损失可能超过闲置 Chunk 容量的减少。查表在三种等价分组映射中表现较好。热申请归还差异仍小，冷路径和尾延迟需进一步受控研究才能确定因果机制。

## 复现

### 无需重新测量的绘图与回放

在仓库根目录可直接用已发布的表格及[延迟直方图](data/latency_histograms.csv)重绘全部 13 张图。[总览图](figures/overview.png)汇集 B1、B2、B3 数据。使用含 NumPy 和 Matplotlib 的 Python 环境（本轮版本 2.5.5 和 3.10.8）。

```bash
mkdir -p build/benchmarks/v2/redraw
export MPLCONFIGDIR="$PWD/build/benchmarks/v2/redraw/mpl"
if [[ -z "${PLOT_PYTHON:-}" && -x ../MyCppContainer/build/benchmark-plot-venv/bin/python ]]; then
    export PLOT_PYTHON="$(realpath -s ../MyCppContainer/build/benchmark-plot-venv/bin/python)"
fi
"${PLOT_PYTHON:-python3}" benchmarks/size_class_allocator/v2/scripts/plot.py build/benchmarks/v2/redraw --published
```

逐样本回放使用下方本机目录，也可将 `RUN` 替换为 ZIP 解压后的顶层目录。原 ZIP 生成于本次分析之前，请使用仓库中的最新脚本。输入包括 `raw/request_traces.csv.gz`（解压后 SHA-256 为 `d044d4ea32a4b990932b61296fb624a640c102d25e827c8908eeb6d9eeb1d1c2`）、B2 内存 CSV 及 60 条 MixedBypass 延迟序列。复算写入新目录，原始归档保留在 Git 之外。

```bash
set -e
RUN="$PWD/build/benchmarks/v2/results/20261218T123047_272811Z"
mkdir -p build/benchmarks/v2
CHECK="$(mktemp -d "$PWD/build/benchmarks/v2/replay.XXXXXX")"
for name in raw environment manifest.json supplemental_manifest.json experiment_matrix.csv; do
    ln -s "$RUN/$name" "$CHECK/$name"
done
python3 benchmarks/size_class_allocator/v2/scripts/summarize.py "$CHECK"
python3 benchmarks/size_class_allocator/v2/scripts/analyze.py "$CHECK"
for name in memory_breakdown conditional_latency; do
    cmp "$CHECK/processed/$name.csv" "benchmarks/size_class_allocator/v2/data/$name.csv"
done
```

### 采集新数据

签出目录需具备 `v1.0.0` 标签与 V2 头文件。运行器从标签导出 V1，从当前工作树复制 V2。确认 `git diff 687a08edd2158a771c1cd6f36e7853d4ac87469d -- include tests CMakeLists.txt` 输出为空，确保实现与测量基线一致。后续版本的工作树可能带入其他头文件。

从仓库根目录以普通用户执行。需要 GCC/C++20、CMake、Ninja、Catch2 3、Google Benchmark 1.9+、Python 3.12+、taskset 及可选 perf。绘图需要 NumPy 和 Matplotlib。可复用已有 Google Benchmark 和绘图环境。运行器创建新 UTC 目录，为两版建立源码快照并分别构建 Debug、ASan/UBSan 和 Release。先执行两版测试、验证与试跑，再正式测量。源码树与历史运行结果均可原样保留。

```bash
taskset -pc $$
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 --smoke
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 \
    --repetitions 5 --min-time 0.1 --samples 100000 --perf-passes 16384
```

若 CPU 20 不可用，显式指定允许的核心。运行器打印结果路径。对新完成的运行执行针对性复测、导出跨版本轨迹、汇总、绘图及打包时，输入其 Run ID。保留历史原始运行。

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v2/results/$RUN_ID"
export TMPDIR="$PWD/$RUN/tmp"
python3 benchmarks/size_class_allocator/v2/scripts/retest_anomalies.py "$RUN"
python3 benchmarks/size_class_allocator/v2/scripts/export_traces.py "$RUN"
bash benchmarks/size_class_allocator/v2/scripts/finish.sh "$RUN"
```

如需从本机已测快照单独构建 Release，使用以下命令。如有需要，通过 benchmark_DIR 或 CMAKE_PREFIX_PATH 提供另一个已有依赖包。

```bash
RUN="$PWD/build/benchmarks/v2/results/20261218T123047_272811Z"
cmake -S "$RUN/source_snapshot/harness" -B build/benchmarks/v2/manual -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ \
    -DV1_INCLUDE="$RUN/source_snapshot/v1/include" \
    -DV2_INCLUDE="$RUN/source_snapshot/v2/include" \
    -DSHARED_BENCHMARKS="$RUN/source_snapshot/shared" \
    -Dbenchmark_DIR="$PWD/../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build"
cmake --build build/benchmarks/v2/manual --parallel 2
taskset -c 20 build/benchmarks/v2/manual/bin/mapping_v1 --benchmark_filter='^B1/V1Arithmetic/Full/Random8/4096$'
taskset -c 20 build/benchmarks/v2/manual/bin/mapping_v2 --benchmark_filter='^B1/V2LUT/Full/Random8/4096$'
```

解压 ZIP 后，`source_snapshot/` 包含两版基线与实际 Harness，归档顶层包含脚本。在解压顶层使用已有 Google Benchmark CMake 包运行，新结果在 build/ 下。归档顶层发布图表与 data 描述本报告，运行特定输出见 raw/、processed/、run_figures/。

```bash
sha256sum -c SHA256SUMS
python3 scripts/run.py --snapshot source_snapshot --cpu 20 \
    --repetitions 5 --min-time 0.1 --samples 100000 --perf-passes 16384
```

原始全量结果保存在 `build/benchmarks/v2/results/20261218T123047_272811Z/`。分析 ZIP `build/benchmarks/v2/MyCppAllocator_V2_Benchmark.zip` 包含原始 JSON/CSV、压缩逐操作延迟、内存和请求轨迹、perf stat、汇编、日志、脚本与基线哈希，旁置 SHA-256 文件验证归档。首次预检因新增运行器日志打开模式问题在测量前停止，修正后新运行全部完成。测后轨迹导出器最初需要链接已有 benchmark 库，调整后成功。正式原始记录一直保留。

原始 ZIP 的 SHA-256 为 `af927dc52f4f2419a56071e5a4188ab2fd77cc4cfcddcb2c9687f6a505d7ea10`.
