# SizeClassAllocator V4 — 空页回收

[English](README.md) · [简体中文](README.zh-CN.md)

[矩阵](data/matrix.csv) · [速度](data/speed.csv) · [PMU](data/pmu.csv) · [内存](data/memory.csv) · [活动](data/activity.csv) · [延迟](data/latency.csv) · [清单](data/inventory.json) · [源码](data/versions.json)

[环境记录](data/environment.txt) · [测量摘要](data/measurement.json) · [复测筛选](data/selection.json)

单线程最终实验。原始完整归档为 `build/benchmarks/v4/MyCppAllocator_V4_Benchmark.zip`（36,894,587 B，SHA-256 cf75119442e7a425ed0207b1ccef3e06bc979ab15def8545fe11c2925c8acfbe）。仓库发布汇总表、代码及图表，逐操作延迟样本、原始 PMU 和轨迹记录保存在本地 ZIP 内。最终整理从归档复算 11 个处理文件、12 张图表，字节完全一致。

本报告记录 **v44_run** 运行。V4 改变页面所有权与空页保留方式，目标是在需求下降后减少滞留内存，并量化再次申请 Page 的代价。所有版本均在相同逻辑轨迹下重新测量。

## 源码与实验版本

V3 使用 v3.0.0（06716f053a45adbe31094c83450a5d5ec74e04bc）。E1 是正式 V4 生产源码（8f8e3dd64644c8fd0a3db57fda5a6740f61bce66）。八个二进制文件使用隔离头文件。ZIP 保存生产源码和测试快照、V3→E1 差异、E1 各变体最小补丁、源码摘要及编译命令。映射、对齐、页布局和非池化路径相同。

| Arm | Limit | Representation | PagePool B | Allocator B |
| --- | --- | --- | --- | --- |
| V3 | unlimited | Available List | 48 | 992 |
| E0 | 0 | None | 48 | 992 |
| E1 | 1 | Single pointer | 56 | 1,152 |
| L1 | 1 | Intrusive list + count | 72 | 1,472 |
| L2 | 2 | Intrusive list + count | 72 | 1,472 |
| L4 | 4 | Intrusive list + count | 72 | 1,472 |
| L8 | 8 | Intrusive list + count | 72 | 1,472 |
| KeepNew | 1 | Single pointer | 56 | 1,152 |

E0 不保留空页。E1 冲突时保留旧页。L1–L8 使用同一侵入式链表及计数器实现，FIFO 复用，KeepOld。KeepNew 与 E1 仅在替换时归还哪一页不同。V3 将 Partial 和 Empty 共存于 Available 中，选择规则与有界策略也不同。E1/L1 的逻辑语义等价，元数据及生成代码有别。

## 环境与方法

Intel Core i9-14900HX，CPU 20（E-core），L1D 32 KiB / 64 B Line / 8 路 / 64 Set；20–23 共享 4 MiB L2，LLC 36 MiB，系统页 4096 B。Arch Linux，GCC 16.2.1，C++20，Release -O3 -DNDEBUG，采用 Google Benchmark 屏障及自定义计时。内核、libc、编译参数、sysfs 调频、perf 选择器及实际命令保存在 environment/ 和 logs/。未调整系统设置。

内核 6.18.64-1-lts，glibc 2.44，powersave，允许 Turbo，全局 SMT 开启，CPU 20 同胞列表仅包含 20。采集时总内存 16,356,089,856 B，可用 5,067,567,104 B。原始命令和逐进程测量记录实际环境。

| Group | Speed | PMU | Trace | Latency |
| --- | --- | --- | --- | --- |
| B1 | 114 | 114 | 114 | 36 |
| B2 | 18 | 18 | 64 | 0 |
| B3 | 140 | 140 | 147 | 42 |
| B4 | 36 | 36 | 44 | 44 |
| Control | 0 | 0 | 0 | 2 |

正式速度进程 1,540，独立复测 1,230（73 组）。PMU 924 个进程，追踪 463 个进程、2,900 个快照。正式/复测延迟进程为 620 / 530，分别取得 26,214,400 / 20,316,160 个操作或独立事件样本，空计时对照合计 655,360 个。

V3、V4 在 Debug、Release 及 ASan+UBSan（启用泄漏检测）下全量通过 113/113、117/117。八个版本验证全部 20 类、FIFO/保留/真实上游归还身份、存活区间不重叠、载荷、异常恢复及总保留量。Debug 和 Sanitizer 短轨迹通过，完整正式矩阵 Smoke 通过。Catch2 初次列举测试时沙箱无法写入 /run/user/1000，改用运行目录内的 XDG_RUNTIME_DIR 后重试通过。

固定种子 42，并沿用 V3 请求定义。Uniform、Random8、Skewed、MixedAlignment 复用 V2/V3 生成器。每轮随机打乱对照组，组内轮换版本。普通速度每进程累计线程 CPU 时间至少 100 ms，每格 5 个独立进程。Cold 的构造析构位于计时外。Warm 与 Repeated 预热一次后持续运行，轮间不 release。Churn 保持 N 个活跃槽位，每轮重放固定 4096 个替换位置。一次申请归还或释放再申请计一个 pair。

Reclaim/Growth/Replace/Reuse/Access 每速度进程执行 2,048 个独立新夹具，采用单调时钟墙钟区间。Regrow 采用 48 个高水位新夹具，按重新申请对象数归一化。初始化、辅助存储准备、此前归还和析构均排除。Reuse、Access 测 n 个块的整批耗时，速度除以 n，独立延迟样本仍为整次事件/整批 ns。缺页探针环绕测量工作，位于时钟区间之外。空计时与事件使用同一时钟和编译器屏障，短事件受其开销影响。

延迟使用独立进程及预分配数组，普通负载分别记录申请/释放区间（每进程各 32,768 个），独立事件每进程 8,192 个。V3/E1 空计时 P50 = 16/16 ns。合并原始样本后按最近秩计算百分位，不剔除、不扣时钟开销。速度 median、mean、样本 SD 及 CV 在进程间计算。正式 CV 中位数 1.80%，27/308 格大于 5%；0 格正式结果的主缺页中位数非零。

独立 PMU 进程使用 Atom perf stat 探测核对的用户态 perf_event_open 事件组。每格 3 个进程，每组 131,072 个普通单位或 512 个独立夹具（Regrow 为 16 个），完整批次向上取整并记录。7,392/7,392 个事件观测有效，最小有效运行比例 100.0%。原始计数按 enabled/running 缩放再除以实际单位数。退休加载 miss（0x8d1、0x20d2）和加载完成页表遍历（0xe08）定义不同。Completed Walks 只涵盖需要页表遍历的转换 miss。独立事件的 PMU 启停在区间两端，会增加用户态插桩指令。

自动复测选择 CV >5%、中位数最大/最小比 >2 或逐进程区间重叠的对照。定向复测包含 B4、B1 独立事件及 MixedAlignment Cold。入选组全部成员再运行五个进程。延迟复测包含入选条件、B4 及计时器。筛选原因见 data/selection.json，各阶段独立汇总。

## B1 · 分配与释放

B1 共 57 组正式速度对照，E1 中位数较低 10 组，较高 47 组，其余相等。各路径分母不同。下表为匹配的 CPU ns/pair。

| MixedAlignment · N=4096 | V3 Direct | E1 Direct | V3 PMR | E1 PMR |
| --- | --- | --- | --- | --- |
| Interleaved | 7.202 | 10.023 | 8.260 | 10.870 |
| Warm | 10.278 | 127.942 | 10.712 | 126.844 |
| Cold | 123.095 | 135.282 | 122.170 | 138.049 |
| Churn | 23.413 | 22.702 | 24.613 | 26.196 |

![Allocation throughput](figures/allocation.png)

| MixedAlignment Warm N=4096 · Direct | V3 | E1 |
| --- | --- | --- |
| Million pairs/s | 97.30 | 7.82 |
| Instructions/pair | 111.79 | 151.27 |
| Cycles/pair | 41.91 | 185.57 |
| Minor faults/batch | 0.00 | 517.01 |
| Page allocations/batch | 0 | 170 |
| Page returns/batch | 0 | 170 |

MixedAlignment Interleaved 两版预热后均没有上游申请或归还，4,096 对操作均使页面变空再复用；E1 还在 Partial List 与保留指针间迁移 Page。受测 MixedAlignment N=4096 Churn 在预热后观察的八轮内均无页面增长、回收或变空转换，Direct 耗时及尾延迟接近，PMR 耗时略有差异。这些结果说明容量持续占用时新增 Empty 检查的实际开销较小。

| MixedAlignment Cold N=4096 | V3 | E1 |
| --- | --- | --- |
| minor_round | 564.17 | 564.19 |
| major_round | 0.00 | 0.00 |

MixedAlignment Warm Direct 从 10.278 升至 127.942 ns/pair，复测 10.259/127.408。E1 每批额外申请、归还 170 页，约 517 次次缺页，V3 接近零。Cold 两版缺页接近，E1 把大量上游归还成本放在计时内的 Drain，V3 在计时外析构时归还。

V4 的 Warm 表示已使用过的分配器。大批量归还后的额外上游申请属于保留策略成本并计入时间。Cold 从零持有页开始，操作系统及上游堆可能已经预热。V4 在计时内 Drain 归还多余空页，V3 部分归还成本发生在计时外析构阶段。完整分配器生命周期需采用不同计时边界。缺页计数按完整测量轮归一化。

| 64 B control | Scope | V3 ns/unit | E1 ns/unit | V3 instructions/unit | E1 instructions/unit |
| --- | --- | --- | --- | --- | --- |
| NonEmpty | CPU pair | 6.795 | 6.676 | 108.0 | 114.0 |
| Retained | CPU pair | 6.780 | 9.661 | 108.0 | 148.0 |
| Reclaim | wall return | 18.250 | 26.357 | 82.0 | 238.0 |
| Growth | wall allocation | 17.502 | 40.953 | 97.0 | 509.0 |
| Cycle | CPU pair | 7.173 | 8.144 | 112.4 | 125.8 |

![Controlled page paths](figures/paths.png)

| 64 B control | Arm | Page allocs | Page returns | Partial→empty | Empty reuse |
| --- | --- | --- | --- | --- | --- |
| NonEmpty | V3 | 0 | 0 | 0 | 0 |
| NonEmpty | E1 | 0 | 0 | 0 | 0 |
| Retained | V3 | 0 | 0 | 4,096 | 4,096 |
| Retained | E1 | 0 | 0 | 4,096 | 4,096 |
| Reclaim | V3 | 0 | 0 | 1 | 0 |
| Reclaim | E1 | 0 | 1 | 1 | 0 |
| Growth | V3 | 0 | 0 | 0 | 1 |
| Growth | E1 | 1 | 0 | 0 | 0 |
| Cycle | V3 | 0 | 0 | 2 | 2 |
| Cycle | E1 | 1 | 1 | 2 | 1 |

NonEmpty 维持两个 64/320 B 活跃块并替换末块，释放不会使页面变空。Retained 保持一个活跃块，每对操作触发 Partial→Empty→Partial。每个观察轮均为 4096 对，零上游调用。Reclaim 准备两个满页，清空 A，再释放 B 除最后一块之外的所有块，计时最后归还。Growth 完成上述替换，填满一个页，然后计时再申请一块。V3 的 Growth 对照仍持有原有容量。Cycle 反复申请 capacity+1 个块再全部归还，轮间不 release，包含增长及回收成本。路径差异同时包含分支、链表和上游变化。

逐操作延迟（墙钟 ns）。

| MixedAlignment · N=4096 | Arm | Operation | P50 | P95 | P99 | P99.9 | Max |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Warm | V3 | allocate | 27 | 33 | 40 | 46 | 51,460 |
| Warm | V3 | deallocate | 21 | 25 | 34 | 38 | 47,535 |
| Warm | E1 | allocate | 23 | 41 | 2,251 | 3,553 | 11,410 |
| Warm | E1 | deallocate | 22 | 59 | 747 | 1,994 | 85,496 |
| Churn | V3 | allocate | 29 | 41 | 45 | 50 | 23,586 |
| Churn | V3 | deallocate | 23 | 37 | 41 | 44 | 5,832 |
| Churn | E1 | allocate | 28 | 40 | 43 | 49 | 6,695 |
| Churn | E1 | deallocate | 23 | 38 | 41 | 44 | 47,308 |

![Allocation and return tails](figures/tails.png)

64 B NonEmpty 的微小耗时差方向与指令数不一致，E1 正式 CV 超过 5%。Retained 增加约 40 条指令/pair，耗时由 6.780 升至 9.661 ns。Reclaim/Growth 为接近计时器开销的单事件测量，必须结合 PMU 与实际归还身份。Warm 申请 P99/P99.9 从 40/46 升至 2,251/3,553 ns，释放从 34/38 升至 747/1,994 ns。E1 复测申请 P99/P99.9 为 2,262/3,586，释放为 750/2,017 ns。所选混合 Churn 的容量大多持续占用，尾延迟保持接近。

## B2 · 内存生命周期

独立追踪通过 PMR 调用同一分配器。上游区间具有唯一申请 ID。参考模型结合块到页的地址掩码及独立类别/容量计算，记录占用，逐操作验证 FIFO 与归还身份，并核对每个快照。raw/trace-formal.jsonl 的 occupancy 项包含申请 ID、上游基址、类别大小及活跃块数。绝对地址受 ASLR 和追踪开销影响。

当前上游字节 = 池化存活请求字节 + 类别取整 + 闲置块字节 + 内嵌页头 + 页尾 + 非池化申请字节。存活块字节 = 请求 + 取整。Locked Idle 是非空页中闲置块的子集，Empty Bytes 包含完整保留空页。利用率为总存活请求（含非池化）/ 上游持有字节，零分母 N/A。静态对象、未追踪动态元数据、堆管理开销和 RSS 单独考虑。

生命周期记录 Initial（空分配器）、Peak、Drawdown、Idle（无操作的快照，不人为休眠）、Regrowth、Drain、Release。HighWater 保留前 N/32 个，LongLived 每 32 个保留一个，RandomHalf 使用 V3 的种子 42 排列保留一半，Drain 全部归还。Regrowth 重放原释放槽位。交替、批量、Churn 另记录 warm/steady/drain，Churn 在预热后观察八轮。

| MixedAlignment · N=16384 | Arm | Peak B | Drawdown B | Pages | Empty pages | Locked idle B | Reclaimed B | Drain B |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| HighWater | V3 | 4,726,784 | 4,726,784 | 728 | 692 | 62,904 | 0 | 4,726,784 |
| HighWater | E1 | 4,726,784 | 299,008 | 53 | 17 | 62,904 | 4,427,776 | 98,304 |
| LongLived | V3 | 4,726,784 | 4,726,784 | 728 | 370 | 2,080,000 | 0 | 4,726,784 |
| LongLived | E1 | 4,726,784 | 2,363,392 | 372 | 14 | 2,080,000 | 2,363,392 | 98,304 |
| RandomHalf | V3 | 4,726,784 | 4,726,784 | 728 | 1 | 2,282,264 | 0 | 4,726,784 |
| RandomHalf | E1 | 4,726,784 | 4,726,784 | 728 | 1 | 2,282,264 | 0 | 98,304 |
| Drain | V3 | 4,726,784 | 4,726,784 | 728 | 728 | 0 | 0 | 4,726,784 |
| Drain | E1 | 4,726,784 | 98,304 | 20 | 20 | 0 | 4,628,480 | 98,304 |

![Lifecycle upstream storage](figures/lifecycle.png)

16,384 对象峰值两版均持有 4,726,784 B。E1 降水位后 HighWater 持有 299,008 B（比峰值低 93.67%），LongLived 持有 2,363,392 B（低 50.00%），RandomHalf 持有 4,726,784 B。分散存活对象锁住大量非空页。E1 全部对象 Drain 后 20 类合计持有 98,304 B，可由 16 × 4,096 + 4 × 8,192 推导；稀疏类别会更低。对应本场景峰值，Drain 已向上游归还 4,628,480 B（97.92%），release 归还其余容量。

![Page capacity decomposition](figures/composition.png)

| MixedAlignment · N=16384 | V3 ns/alloc | E1 ns/alloc | V3 new pages | E1 new pages |
| --- | --- | --- | --- | --- |
| HighWater | 10.752 | 50.844 | 0 | 675 |
| LongLived | 7.860 | 11.246 | 0 | 356 |
| RandomHalf | 12.892 | 11.350 | 0 | 0 |

HighWater 降水位实际归还 675 页，LongLived 归还 356 页，RandomHalf 未归还；唯一空页未超过 E1 上限。重新增长成本大体体现该差异。RandomHalf 的独立速度复测排名反转（V3 13.410、E1 18.734 ns/alloc，CV 均超过 30%），尽管页面增长次数完全一致，其相对耗时仍不可靠。

Regrow 仅计时已释放槽位的重新申请，初始峰值和降水位在区间外建立。保留更多空页可减少部分申请调用，同时增加滞留容量。归还上游后操作系统未必立即回收物理内存。

## B3 · 保留上限与管理结构

Repeated Batch 使用 64 B、320 B 类别的 1/2/4/8/16 个满页，以及 1 页和 8 页后加 1 块的边界。链表变体结构与 FIFO 选择相同，E1/L1 逻辑等价。追踪记录预热后 4 批及逐批增量。64 B 容量为 63 块，320 B 容量为 25 块，每轮按创建顺序归还全部对象。

| Arm | N=63 ns/pair | N=64 ns/pair | N=64 new pages/batch | N=1008 ns/pair | N=1008 new pages/batch | N=1008 drain B |
| --- | --- | --- | --- | --- | --- | --- |
| V3 | 7.049 | 7.308 | 0 | 7.773 | 0 | 65,536 |
| E0 | 8.539 | 9.149 | 2 | 9.115 | 16 | 0 |
| E1 | 7.587 | 7.986 | 1 | 9.077 | 15 | 4,096 |
| L1 | 7.877 | 8.661 | 1 | 9.429 | 15 | 4,096 |
| L2 | 7.771 | 8.047 | 0 | 9.344 | 14 | 8,192 |
| L4 | 7.771 | 7.971 | 0 | 9.294 | 12 | 16,384 |
| L8 | 7.907 | 8.101 | 0 | 9.119 | 8 | 32,768 |

![Repeated batch time](figures/retention_speed.png)

![Retained space and upstream calls](figures/retention_space.png)

![Single-pointer and list representation](figures/representation.png)

| Fixed320A8 Repeated N=400 | Formal ns/pair | Retest ns/pair | Minor faults/batch | Page allocs/batch | Drain B |
| --- | --- | --- | --- | --- | --- |
| V3 | 8.067 | 8.225 | 0.000 | 0 | 131,072 |
| E0 | 90.195 | 91.644 | 32.000 | 16 | 0 |
| E1 | 83.264 | 82.914 | 28.000 | 15 | 8,192 |
| L1 | 83.491 | 83.411 | 28.000 | 15 | 8,192 |
| L2 | 73.774 | 73.516 | 24.000 | 14 | 16,384 |
| L4 | 55.212 | 55.334 | 16.000 | 12 | 32,768 |
| L8 | 10.699 | 10.749 | 0.000 | 8 | 65,536 |

| MixedAlignment Warm N=4096 | Formal ns/pair | Retest ns/pair | New pages/batch | Minor faults/batch | Drain B |
| --- | --- | --- | --- | --- | --- |
| V3 | 10.240 | 10.249 | 0 | 0.00 | 1,228,800 |
| E0 | 137.712 | 136.318 | 190 | 565.01 | 0 |
| E1 | 126.978 | 125.088 | 170 | 517.00 | 98,304 |
| L1 | 127.401 | 127.357 | 170 | 517.01 | 98,304 |
| L2 | 69.830 | 69.127 | 157 | 247.00 | 167,936 |
| L4 | 16.226 | 16.308 | 135 | 0.00 | 290,816 |
| L8 | 15.600 | 15.776 | 100 | 0.00 | 499,712 |

![Mixed workload capacity and faults](figures/mixed_retention.png)

受测 Fixed64A8 Repeated Batch（4 KiB Page）的所有保留策略每批次缺页中位数均接近零，包括持续进行上游申请释放的 E0/E1。Fixed320A8（8 KiB Page）N=400 时，E0/E1/L2/L4/L8 分别约为每批 32、28、24、16、0 次缺页，L8 仍需每批申请 8 页。Page Size、Alignment、底层堆布局、空闲 Chunk 合并、首次触碰及 glibc 回收/复用策略可能共同影响结果。本轮未观测具体 trim 操作，也未确定较大页面无法复用已建立的物理页映射。trim threshold 可作为后续独立堆策略研究方向。

MixedAlignment Warm 中 L4 是该测量下较好的折中，16.226 ns/pair、保留 290,816 B，L8 为 15.600 ns/pair、499,712 B。Fixed320A8 N=400 时 L8 相较 L4 仍具有明显耗时优势（10.699 对 55.212 ns/pair，复测方向一致）。E1、L1 页数一致，L1 额外持有尾指针及计数器，并在空页转换时维护链表链接。其分配器大小 1,472 B，高于 E1 的 1,152 B。代码布局和上游行为也可能影响耗时差异。

64 B 的单页边界上，N 从 63 增至 64 时 E1/L1 每轮需一页新容量，L2 及更高策略可复用两个保留页。320 B N=400 时 E1/L4/L8 为 83.264、55.212、10.699 ns/pair，复测保持这一模式。MixedAlignment Warm N=4096 中 L4、L8 每轮仍申请 135、100 页，但次缺页降为零、时间骤降，复测保持这种非线性效应。对齐的堆申请及首次触碰/物理页复用可能贡献差异，尚未隔离具体 libc 策略或堆布局。

当单轮页数超过保留上限时，实际增长次数发生变化，速度差还可能与上游申请、归还、缓存及缺页有关。E1 和 L1 在这些轨迹中保留字节与调用次数相同，但对象大小和代码生成有别。保留容量应根据批量规模、空闲期间和内存预算权衡，当前数据无法确定普适最优值。

## B4 · 保留旧页与保留新页

E1 与 KeepNew 均最多持有一个空页。先填满并初始化 A、B 两页，先清空 A，再清空 B 除最后一块。测量的替换是 B 的最后归还，确实触发一次上游归还。KeepOld 保留申请 ID A，KeepNew 保留 B，追踪验证真实归还及复用归属。Immediate 无额外干扰；Between 在 A/B 清空之间扫描预分配 256 KiB 缓冲区的每条 Cache Line 一字节；After 在替换完成后、复用前扫描同一缓冲区。对照逻辑一致。

下表 Replace 以最后一次归还的墙钟 ns 计，Reuse、Access 为整页事件按块数归一化的墙钟 ns/块。Access 在重新分配后执行 memset 初始化及校验和观测。嵌套 Upstream P50/P99 通过独立计时的转发 Resource 测真实归还耗时，不能直接从完整归还减去以推导精确链表成本。

| 320 B fixture | E1 formal | KeepNew formal | E1 retest | KeepNew retest |
| --- | --- | --- | --- | --- |
| Replace / Immediate | 28.819 | 34.558 | 28.931 | 32.266 |
| Replace / Between | 41.514 | 44.161 | 42.179 | 44.014 |
| Reuse / Immediate | 4.018 | 4.069 | 4.065 | 4.013 |
| Reuse / Between | 4.559 | 4.150 | 5.041 | 4.193 |
| Reuse / After | 5.038 | 4.915 | 4.933 | 4.831 |
| Access / Immediate | 8.195 | 8.198 | 8.202 | 8.201 |
| Access / Between | 9.334 | 9.343 | 9.330 | 9.483 |
| Access / After | 9.433 | 9.364 | 9.374 | 9.358 |

| 320 B nested upstream return · wall ns | E1 P50 | KeepNew P50 | E1 P99 | KeepNew P99 |
| --- | --- | --- | --- | --- |
| Immediate | 21 | 23 | 22 | 24 |
| Between | 33 | 40 | 36 | 57 |

![Replacement and upstream return](figures/replacement.png)

![Reuse and payload access](figures/reuse.png)

| 320 B Reuse | Arm | Instructions/block | L1 misses/block | L3 misses/block | Walks/block |
| --- | --- | --- | --- | --- | --- |
| Immediate | E1 | 60.440 | 0.078 | 0.000 | 0.000 |
| Immediate | KeepNew | 60.440 | 0.079 | 0.000 | 0.000 |
| Between | E1 | 60.440 | 0.884 | 0.000 | 0.000 |
| Between | KeepNew | 60.440 | 0.861 | 0.000 | 0.000 |
| After | E1 | 60.440 | 1.260 | 0.000 | 0.000 |
| After | KeepNew | 60.440 | 1.275 | 0.000 | 0.000 |

![Reuse PMU counters](figures/reuse_pmu.png)

| Repeated capacity+1 · CPU ns/pair | E1 formal | KeepNew formal | E1 retest | KeepNew retest |
| --- | --- | --- | --- | --- |
| Fixed64A8 | 8.270 | 9.161 | 8.273 | 8.615 |
| Fixed320A8 | 9.972 | 11.346 | 9.978 | 11.445 |

320 B 下 KeepNew 在 Between 干扰后的复用更快（4.150 对 4.559 墙钟 ns/块，复测 4.193 对 5.041），Immediate 复用和 Access 接近。Replace Immediate 及两组 capacity+1 Cycle 的正式和复测均支持 KeepOld。两种策略的退休 L1 miss 差距远小于干扰本身带来的增长。观测到的复用收益具有条件性，尚不足以确认 KeepNew 的完整生命周期净收益。

最近清空的页可能保有更热的块或元数据，归还较旧页时的局部性也可能较差。这些属于待验证推测，Cache/TLB 计数不足以证明普适局部性优势。两种策略归还的上游对齐分配也不同，可能改变堆行为。计数与计时为分离执行，排名可能随 Page Size、干扰和阶段变化。此实验研究两种确定页历史中的时间局部性，尚不足以推导一般 LRU 策略或空间局部性效应。

## 限制与复现

单线程、单机。CPU Affinity 仍受共享 Cache 相邻核心、中断、频率与 ASLR 影响。Upstream 行为依赖 libc。时钟及追踪会影响执行，短事件尤其明显。PMU 为分阶段用户态观测，缺失记 N/A。原始延迟保留时钟开销及所有异常值。五次进程采样的估计精度有限。全部正式与复测数据均保存，包括不利结果。

从仓库根运行，确保 CPU 20 可用。依赖 GCC/C++20、CMake、Ninja、Catch2 3、Google Benchmark 1.9+、Python 3.12+、taskset、perf、NumPy、Matplotlib。运行器查找相邻已有 Google Benchmark 构建，BENCHMARK_DIR 和 PLOT_PYTHON 可指定其他依赖。新运行不会替换旧归档。

```bash
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --finish
```

重新汇总并打包当前运行，无需重新测量。

```bash
bash benchmarks/size_class_allocator/v4/scripts/finish.sh build/benchmarks/v4/results/v44_run
```

在解压后的 ZIP 根目录验证清单并独立复算 CSV 和图表。如需重建实测版本，设置 FROZEN 为归档的 source 目录并使用同一运行器及可用 Benchmark 包。gzip 延迟数组为小端无符号 64 位纳秒，分段数组前半为申请样本。

```bash
python3 -B -c 'import hashlib,json,pathlib; m=json.load(open("manifest.json"))["files"]; assert all(hashlib.sha256(pathlib.Path(k).read_bytes()).hexdigest()==v["sha256"] for k,v in m.items()); print(len(m))'
python3 -B benchmarks/size_class_allocator/v4/scripts/summarize.py .
MPLCONFIGDIR="$PWD/build/mpl" XDG_CACHE_HOME="$PWD/build/cache" python3 -B benchmarks/size_class_allocator/v4/scripts/plot.py .
FROZEN="$PWD/source" python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --finish
```

单线程正式实现确定保留 E1 KeepOld，获得可预测的每类一页保留上限和较小元数据。较大保留上限与 KeepNew 保留为实验对照。至此 V1–V4 开发结束，并发分配器属于后续单独设计的研究阶段。
