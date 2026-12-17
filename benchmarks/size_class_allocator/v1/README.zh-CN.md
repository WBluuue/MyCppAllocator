# SizeClassAllocator V1 性能研究

[English](README.md) · [简体中文](README.zh-CN.md)

[实验总览](../../README.zh-CN.md) · [实验矩阵](data/experiment_matrix.csv) · [用例统计](data/benchmark_summary.csv) · [源码哈希](data/source.sha256)

## 概览

V1 用数组存放 64 个可增长的池。映射同时考虑大小和对齐，步长 8 B，池化上限 512 B，最大池化对齐 64 B。每个池先复用归还的块，再推进分配指针，按需申请 Chunk。超出大小或对齐范围的分配由 vector 管理。直接接口与 PMR 适配器共用同一核心。

三项结果影响下一版设计。Random 批量中，取整损失不到存活块字节的 4%，小批量却只用到约五分之一的上游容量。Mixed Churn 中 Direct 的中位数优于 StdPool，P99 落后。非池化归还时，存活规模越大，记录位置的影响越显著。

| 组别 | 研究问题 | 正式规模 |
| --- | --- | ---: |
| B1 | 请求顺序和复用方式如何影响每对操作的耗时？ | 105 个用例 |
| B2 | 线性查找成本如何增长？ | 96 个用例 |
| B3 | Chunk 与描述符扩容边界如何影响耗时？ | 16 个用例 |
| B4 | 延迟构造池能节省哪些成本？ | 42 个用例 |
| B5 | Chunk 容量策略如何权衡时间和空间？ | 72 个用例 |
| B6 | 哪些差异在 PMR 容器中仍然可见？ | 96 个用例 |
| B7 | 容量消耗在哪里？ | 193 条轨迹，1,925 个快照 |
| B8 | 尾延迟与典型操作有何差别？ | 含空计时的 34 组序列 |

全部组完成。B1–B6 共 427 个用例、2,135 次正式重复，另有 75 次复测独立保存。B8 包含 2,580,000 个操作样本和 100,000 个空计时样本。Release 回归通过 106/106。单独的 Sanitizer 构建完成验证、B1–B6 试跑、B7 和 B8 短轨迹，日志未见诊断。

## 实验环境

| 项目 | 记录值 |
| --- | --- |
| CPU | Intel Core i9-14900HX · x86-64 · taskset CPU 2 · SMT sibling 3 |
| OS | Arch Linux · Linux 6.18.64-1-lts |
| Power | powersave · SMT on · Turbo allowed |
| Toolchain | GCC 16.2.1 · libstdc++ 20260810 · CMake 4.5.1 · Ninja 1.13.2 |
| Build | Google Benchmark 1.9.4 · Release `-O3 -DNDEBUG -std=c++20 -Wall -Wextra -Wpedantic` |
| Run | `20261217T154356_286711Z` · seed 42 · 5 repetitions · `--benchmark_min_time=0.1s` |
| Measurement HEAD | `allocator/v1` · `0fb4790ce5169568ef59d172418221df681f8a9a` · dirty |
| Published baseline | `v1.0.0` · `3adf7d28d0d3fba9cb6058dee910f8f78d6d35e1` |

测量时实验工程尚未跟踪，已跟踪文件的暂存和未暂存差异均为空。测量清单中全部 38 个文件与标签一致，覆盖生产代码、测试和实验输入。提交 `1ce129b` 加入实验工程和交付工具。[环境与归档来源](data/environment.txt)

## 实验方法

**对照组。** Direct 直接调用 SizeClassAllocator。PMR、StdPool、NewDelete 通过 `memory_resource` 分别调用 SizeClassResource、`unsynchronized_pool_resource` 和 `new_delete_resource()`，最后一项也作为其他组的上游。StdPool 实测 `max_blocks_per_chunk=16384`、`largest_required_pool_block=4096`。FixedPool 匹配物理块大小、池对齐、容量和 Growable 策略。

**轨迹。** [生成器](../../common/workload.hpp) 使用 `mt19937(42)` 预生成 4,096 个请求及替换槽位。下文大小和对齐均以字节计。归还时使用原始参数。[映射直方图](data/workload_histograms.csv) 中类别 0 表示非池化。

- Fixed 重复 8/8、24/8、64/8、64/64、256/16 或 512/64 中的一种。Unpooled 重复 4096/16。
- Uniform 循环访问 8/8、16/16、24/8、32/32、64/64、96/32、256/16、512/64。ShuffledUniform 只打乱同一组请求的顺序。
- Random 均匀抽取 1–512 的大小和 1 到 64 之间七种二次幂对齐，映射后各类频率不同。Mixed 约 10% 为非池化，本次共 420 个，分别为 152 × 513/8、139 × 4096/16 和 129 × 32/128。

**计时。** 各组在不同进程中串行运行，组内按注册顺序执行。0.1 s 用于校准迭代次数。除特别注明外，B1–B6 取五次重复均值的中位数。一对操作为一次申请和归还，或一次替换。CPU ns/pair 衡量循环成本，Real 为经过的墙钟时间。吞吐取每次重复速率的中位数。[同条件比值](data/comparison_summary.csv) 用基线耗时除以候选耗时，大于 1 表示候选更快。B1–B3 基线为 Direct，B4 为 Array，B5 为 Hybrid，B6 为 PMR。

B2 的单项与查找、B3、B4 的构造、析构和激活均使用 `event_ns`，以单调时钟测内部操作。外层 CPU 与墙钟时间包含状态准备。B8 保留各次间隔。所有结果均保留计时器开销。

**复测。** [12 个用例](data/recheck.csv) 的 CV 超过 5%，按可执行文件分组另测，每项五次。Direct 首次申请和 FixedPool 第 65 次申请仍超过 5%（12.27% 和 6.26%）。三个独立 B4 进程另有 15 次重复。主矩阵保留原值。

## B1 — 基础分配性能

Interleaved Warm 每次申请后立即归还。Batch Warm 连续申请前 N 个请求，按 FIFO 归还。两者计时前均预跑一轮。Batch Cold 每轮新建分配器，排除构造、析构和调用方缓冲准备，计入首次 Chunk 申请与逐个归还。Cold 只描述池容量状态。NewDelete 没有独立池，预热后非池化请求仍可访问上游。

Churn 先填满 N 个存活槽并预跑一轮替换，每对操作归还并补上一个选定槽，排除最终清理。Interleaved 与 Churn 每轮 4,096 对，Batch 和 Cold 每轮 N 对。最后一列为适用场景的独立固定池。

| 模式 · 轨迹 · N（CPU ns/pair） | Direct | PMR | StdPool | NewDelete | FixedPool |
| --- | ---: | ---: | ---: | ---: | ---: |
| Interleaved · Fixed64A8 · 4096 | 2.16 | 2.58 | 12.91 | 7.25 | 0.42 |
| Interleaved · Uniform · 4096 | 2.12 | 2.53 | 13.90 | 7.75 | — |
| Interleaved · ShuffledUniform · 4096 | 2.20 | 2.56 | 20.98 | 9.70 | — |
| Interleaved · Random · 4096 | 2.20 | 2.55 | 22.36 | 8.88 | — |
| Cold · Fixed64A8 · 4096 | 4.81 | 4.48 | 15.71 | 20.39 | — |
| Batch · Fixed64A8 · 4096 | 2.72 | 3.72 | 12.73 | 17.19 | 3.35 |
| Churn · Mixed · 256 | 5.89 | 6.92 | 33.80 | 13.83 | — |
| Churn · Mixed · 4096 | 11.62 | 12.72 | 43.14 | 15.46 | — |

![B1 · CPU ns/pair](figures/B1_pairs.png)

FixedPool 单地址循环容易被编译器优化，0.42 ns/pair 不能预测独立一次申请的延迟。热批量 4,096 块时 Direct 反而领先 FixedPool。洗牌对 StdPool 的影响比 Direct 大。Mixed Churn 从 256 到 4,096 时 Direct 耗时接近翻倍。PMR 可能被去虚拟化，这组对照无法分离虚调用成本。

## B2 — 非池化申请与查找

| 请求（CPU ns/pair） | Direct | PMR | StdPool | NewDelete |
| --- | ---: | ---: | ---: | ---: |
| 513/8 | 9.42 | 9.05 | 13.92 | 7.35 |
| 4096/16 | 23.65 | 23.81 | 12.57 | 21.49 |
| 65536/64 | 22.23 | 22.10 | 25.93 | 20.50 |
| 32/128 | 10.02 | 9.36 | 14.61 | 7.87 |

对 4096/16 单独计时，Direct 申请为 23.82 墙钟 ns，归还为 16.47 墙钟 ns。相加会计入两次时钟开销，也与上表口径不同。StdPool 可以池化部分绕过 V1 池的请求。

查找实验每次事件后恢复 N 条存活的 4096/16 记录，外部数组同步末项填空后的顺序。First、Middle 和 Last 对应索引 0、N/2 和 N−1，Random 使用预生成位置。理论检查数为索引加一。Slots 在预分配存储中复用一个对齐空位，用于机制对照。

| 位置 · 轨迹 · N（墙钟 ns/次归还） | Direct | Slots |
| --- | ---: | ---: |
| Last · Lookup4096A16 · 64 | 29.31 | 28.44 |
| Last · Lookup4096A16 · 256 | 77.92 | 70.14 |
| Last · Lookup4096A16 · 1024 | 241.29 | 228.58 |
| First · Lookup4096A16 · 1024 | 16.36 | 12.41 |
| Middle · Lookup4096A16 · 1024 | 127.88 | 121.72 |
| Random · Lookup4096A16 · 1024 | 137.54 | 121.51 |

![B2 · 4096/16](figures/B2_lookup.png)

两种上游均显示位置越靠后，增长越明显。已知位置后删除记录的元数据操作为 O(1)，查找最坏为 O(N)。Slots 仍包含查找、所有权转移与归还记录操作，不能据此推算固定的单元素检查成本。

## B3 — FixedBlockPool 增长

每个样本使用计时外准备的新分配器。64/8 请求映射到 64 B 块，对齐 64 B，每个 Chunk 容纳 64 块。序号 0 表示预置空闲链表。

| 路径 · 请求 · 序号（墙钟 ns/次申请） | Direct | FixedPool |
| --- | ---: | ---: |
| Reuse · Fixed64A8 · 0 | 12.26 | 11.30 |
| Bump · Fixed64A8 · 2 | 11.92 | 11.50 |
| First · Fixed64A8 · 1 | 30.73 | 30.28 |
| Growth · Fixed64A8 · 65 | 34.33 | 32.46 |
| Growth · Fixed64A8 · 129 | 31.43 | 30.59 |
| Growth · Fixed64A8 · 193 | 31.68 | 30.58 |
| Metadata · Fixed64A8 · 257 | 40.97 | 39.01 |
| Metadata · Fixed64A8 · 513 | 52.32 | 54.63 |

![B3 · Fixed64A8](figures/B3_growth.png)

第 257 次申请引入第 5 个 Chunk，超出 `SmallVector` 的 4 个内联描述符。第 513 次引入第 9 个，超过堆上初始容量 8。源码确认翻倍规则，`validate` 核对上游次数。两次事件都包含 Chunk 申请与元数据扩容，减去早期补充耗时无法单独得到描述符搬迁成本。

## B4 — 池元数据管理

Array 为生产 V1。OptionalLazy 在内嵌槽中按需构造池，UniquePtrLazy 首用时单独分配每个池。[实验变体](variants/policies.hpp) 仅接受池化轨迹。激活从分配器构造后开始，向前 N 类各申请一块，包含首次 Chunk 申请。

| 变体 | sizeof（B） | 64 类动态池负载（B） | 构造（墙钟 ns） | 析构（墙钟 ns） | 空生命周期（CPU ns） | 激活 1 类（墙钟 ns） | Random 热循环（CPU ns/pair） |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Array | 16,928 | 0 | 121.89 | 38.79 | 147.47 | 30.37 | 2.38 |
| OptionalLazy | 17,440 | 0 | 67.38 | 22.94 | 70.33 | 28.55 | 2.04 |
| UniquePtrLazy | 544 | 16,896 | 13.62 | 30.53 | 27.99 | 32.68 | 2.10 |

[不同活跃类数的元数据](data/metadata.csv) 显示每个 FixedBlockPool 占 264 B。全部激活时 UniquePtrLazy 合计 17,440 B，尚未计入堆管理开销。OptionalLazy 为空也保留所有槽。UniquePtrLazy 同时改变布局、间接访问和构造时机。末列为 Interleaved，下图还包含 Batch 和 Churn。

![B4 · 1 / 8 / 16 / 32 / 64](figures/B4_metadata.png)

| Activate64 | 主矩阵（墙钟 µs/批） | 主矩阵 CV | 独立进程（墙钟 µs/批） | 独立 CV |
| --- | ---: | ---: | ---: | ---: |
| Array | 18.086 | 2.52% | 18.540 | 4.90% |
| OptionalLazy | 1.710 | 0.37% | 18.598 | 4.08% |
| UniquePtrLazy | 2.589 | 0.96% | 2.489 | 1.65% |

在[独立进程](data/isolated_B4.csv)中，OptionalLazy 对 Array 的表观优势消失。低进程内 CV 仍可能伴随跨运行系统性差异，原因尚未确认。下图两侧分别展示激活耗时与 B8 延迟，各自使用独立坐标轴。

![B4 Activate64 · B8 MixedChurn](figures/sensitivity.png)

## B5 — Chunk 容量策略

FixedCount 固定 64 块，FixedBytes 为 `floor(4096 / block_size)`，生产 Hybrid 在 FixedBytes 上设 16 块下限。对照保留立即构造的数组、映射和池算法。冷批量覆盖 8、64、256、512 B 与 16、64、256、4,096 个对象。[时间与空间表](data/time_space.csv) 匹配两次独立测量。冷热批量的空间数据均取从空状态开始的一次填充，不累计热循环。

| 模式 · 轨迹 · N（CPU ns/pair） | Hybrid | FixedBytes | FixedCount |
| --- | ---: | ---: | ---: |
| Cold · Fixed512A64 · 16 | 21.35 | 21.67 | 20.43 |
| Cold · Fixed512A64 · 4096 | 67.92 | 70.41 | 63.79 |
| Batch · Fixed512A64 · 4096 | 4.86 | 4.79 | 3.94 |
| Cold · ShuffledUniform · 4096 | 16.17 | 15.86 | 3.58 |
| Batch · ShuffledUniform · 4096 | 3.37 | 3.42 | 3.54 |
| Churn · ShuffledUniform · 4096 | 3.42 | 3.69 | 3.63 |
| Churn · Random · 256 | 2.91 | 3.08 | 3.13 |

16 × 512 B 时，FixedCount 保留 32 KiB，利用率 25%。Hybrid 与 FixedBytes 分别申请一个和两个 Chunk，均保留 8 KiB，利用率 100%。4,096 个对象时三者均保留 2 MiB，FixedCount、Hybrid、FixedBytes 分别调用上游 64、256、512 次。

**ShuffledUniform 冷批量最快的是 FixedCount。** 请求共 516,096 B，它用了 64 个 Chunk，峰值和保留均为 516,096 B。Hybrid 与 FixedBytes 分别用了 96、128 个 Chunk，峰值和保留均为 523,392 B。每个 Chunk 对应一次上游调用。热批量约 3.4–3.5 ns/pair。冷批量的大幅差距仍需控制顺序、独立复测，原因未定。

![B5 · Hybrid / FixedBytes / FixedCount](figures/B5_policy.png)

## B6 — PMR 容器

只替换资源。`std::pmr::vector<int>`、`list<int>`、`unordered_map<int,int>` 使用相同洗牌整数输入，字符串使用重复字符。端到端耗时包含元素操作、搬迁、申请和归还。新容器计入构造与析构，Reuse、Clear 和 Churn 保留容器，排除初始建立与最终销毁。前端申请次数由独立探针记录。

| 模式 · 容器 · N（CPU ns/完整负载） | PMR | StdPool | NewDelete |
| --- | ---: | ---: | ---: |
| Push · Vector · 1024 | 578.21 | 658.18 | 607.44 |
| Reserve · Vector · 1024 | 428.46 | 427.23 | 431.79 |
| Reuse · Vector · 1024 | 414.28 | 418.67 | 420.08 |
| Build · List · 1024 | 4629.58 | 16313.64 | 19297.61 |
| Clear · List · 1024 | 4611.12 | 16063.12 | 19195.54 |
| Churn · List · 1024 | 5632.56 | 20665.19 | 10519.85 |
| Build · Map · 1024 | 10284.29 | 22033.26 | 26790.59 |
| Reserve · Map · 1024 | 7496.35 | 18511.97 | 22056.56 |
| Churn · Map · 1024 | 9745.31 | 25582.70 | 14348.63 |
| Assign · String · 8 | 2.17 | 2.16 | 2.14 |
| Assign · String · 32 | 6.54 | 18.59 | 11.36 |
| Assign · String · 1024 | 17.11 | 19.37 | 13.21 |
| Append · String · 1024 | 562.13 | 609.96 | 572.45 |

- **Vector。** Push、Reserve、Reuse 分别申请 11、1、0 次。Reserve 计入 `reserve`，Reuse 清空再填充。Sized 用 `assign(n,42)`，元素工作量不同。
- **List。** Build 销毁新建链表，Clear 保留链表并释放节点，Churn 做 1,024 次头删尾插。三者均发出 1,024 次节点申请，本组 PMR 均领先。
- **Map。** `max_load_factor=1` 时，Build 与 Reserve 最终分别有 1,109、1,031 个桶，发出 1,031、1,025 次申请。Churn 做 1,024 对 erase/emplace，桶数保持 1,109。rehash 标志只比较起末桶数，包含 reserve 影响。Churn 中 NewDelete 快于 StdPool。
- **String。** 本机空串容量为 15。赋值 8 B 使用内联存储，32 B 发出一次小请求，1,024 B 在 V1 需要非池化存储。逐字符追加 1,024 次发出七次申请。长串赋值由 NewDelete 领先。SSO 和桶策略依赖标准库。

![B6 · PMR containers](figures/B6_containers.png)

## B7 — 内存效率

独立追踪资源包装 new/delete。请求量为原始存活大小之和，存活块量为映射后大小之和，非池化按 `max(1, bytes)` 计。内部碎片为块量减请求量，碎片率以块量为分母。利用率为请求量除以上游当前未归还字节。分母为零及标准分配器未知的内部块大小记为 `N/A`。

| Direct 批量 | 请求 B | 存活块 B | 碎片 B | 碎片率 | 满载及峰值 B | 保留 B | 利用率 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Uniform 4096 | 516,096 | 516,096 | 0 | 0% | 523,392 | 523,392 | 98.61% |
| Random 256 | 64,214 | 66,640 | 2,426 | 3.64% | 320,016 | 320,016 | 20.07% |
| Random 4096 | 1,046,298 | 1,086,232 | 39,934 | 3.68% | 1,247,968 | 1,247,968 | 83.84% |
| Mixed 4096 | 1,584,584 | 1,620,968 | 36,384 | 2.24% | 1,759,352 | 1,107,904 | 90.07% |

Random 在 N=256 时触及 62 类，申请 62 个 Chunk。上游占用 320,016 B，其中 253,376 B 位于存活块之外。N=4096 时 64 类共使用 230 个 Chunk。由此可区分闲置 Chunk 容量与取整损失。Mixed 逐个归还非池化存储。

[内存轨迹汇总](data/memory_summary.csv) 对应空、满载、归还一半、逐个归还完毕和整体释放。Churn 每 256 次替换采样，至 8,192 次，汇总取最后一次替换后的存活状态。Direct Mixed Churn 在 4,096 个存活对象时累计申请 3,204,176 B，峰值 1,958,752 B，末次替换后占用 1,909,664 B。`chunks` 排除非池化调用。全部 193 条轨迹最终追踪余额为 0 B，NewDelete 仅观察逐个归还后的状态。

![B7 · upstream bytes](figures/B7_memory.png)

## B8 — 延迟分布

独立程序使用 `steady_clock` 和编译器屏障为单次操作计时，提前分配样本空间，复用预生成轨迹并保留全部数值。分位数采用最近秩法，取排序后从 1 开始第 `ceil(p × count)` 项。Fixed、ShuffledUniform、Random 测热申请归还对。MixedChurn 测 4,096 个存活块中的一次替换。Unpooled 分别测 4096/16 申请和归还。Growth 在新准备的状态下仅计一次申请。

| 事件（墙钟 ns） | 样本 | 均值 | P50 | P95 | P99 | P99.9 | 最大值 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Empty timer | 100,000 | 9.83 | 10 | 11 | 11 | 12 | 170 |
| Direct · MixedChurn | 100,000 | 27.97 | 20 | 93 | 131 | 166 | 4,099 |
| PMR · MixedChurn | 100,000 | 28.23 | 20 | 95 | 134 | 164 | 3,581 |
| StdPool · MixedChurn | 100,000 | 57.13 | 56 | 76 | 85 | 145 | 4,509 |
| NewDelete · MixedChurn | 100,000 | 29.64 | 24 | 57 | 121 | 185 | 7,332 |
| Direct · Growth65 | 10,000 | 37.90 | 37 | 49 | 51 | 53 | 2,775 |
| Direct · Growth257 | 10,000 | 49.45 | 48 | 57 | 67 | 86 | 3,770 |
| Direct · Growth513 | 10,000 | 59.59 | 57 | 77 | 84 | 94 | 256 |

**排名发生反转。** MixedChurn 的 P50 为 Direct 20 ns、StdPool 56 ns，P99 则为 131 和 85 ns。CCDF 展示超过各阈值的比例。时序图仅展示前 1,000 次替换。[全部延迟序列汇总](data/latency_summary.csv) 保留最大值。未将尖峰归因于具体机制。

![B8 · CCDF, histogram, trace and growth](figures/B8_latency.png)

## 局限

- 单平台、单线程，物理核共享，保留调频、Turbo、SMT 和 ASLR。系统负载、分配器缓存、用例顺序和进程历史均可能影响结果。合成轨迹未模拟通用对象生命周期。
- 计时循环含索引与记录操作。PMR 派发和容器增长受编译器及标准库影响。尚无硬件计数器或汇编分析支持微架构归因。
- 接近空计时开销时，小差异难以解释。增长事件每组 P99.9 以上仅约 10 个观测，无法将条件事件分位数直接拼成整体 P99。
- 探针看不到 vector 与 SmallVector 的堆元数据、探针自身存储及堆管理开销。未知字节不能按零处理。`release()` 后可能保留元数据容量。上游统计无法确定 RSS 或归还操作系统的字节数。

## 复现

参见[依赖与复测命令](../../README.zh-CN.md)。从 Git 复现测量源码时，将标签导出到新目录。也可从归档的 `source_snapshot/` 开始。标签中的实验工程使用原文档布局。

```bash
if [[ -f ../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build/benchmarkConfig.cmake ]]; then
    export CMAKE_PREFIX_PATH="$PWD/../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
fi
if [[ -x ../MyCppContainer/build/benchmark-plot-venv/bin/python ]]; then
    export PLOT_PYTHON="$PWD/../MyCppContainer/build/benchmark-plot-venv/bin/python"
fi
mkdir -p build
V1_TREE="$(mktemp -d "$PWD/build/v1-source.XXXXXXXX")"
git archive v1.0.0 | tar -x -C "$V1_TREE"
cd "$V1_TREE"
```

在选定根目录执行试跑和全量测量。另列的命令仅正式测量 B2。

```bash
mkdir -p build/benchmarks/v1/tmp
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
cmake -S benchmarks -B build/benchmarks/v1 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build/benchmarks/v1 --parallel 2
bash benchmarks/scripts/run_v1.sh --smoke --cpu 2
bash benchmarks/scripts/run_v1.sh --full --cpu 2 --repetitions 5 --min-time 0.1
```

```bash
bash benchmarks/scripts/run_v1.sh --group B2 --cpu 2
```

全量与单组命令均自动分析。如对新生成的 `--measure-only` 结果分步操作，在下方输入运行编号。绘图解释器须含 NumPy 和 Matplotlib。

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v1/results/$RUN_ID"
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
export MPLCONFIGDIR="$TMPDIR/mpl" XDG_CACHE_HOME="$TMPDIR/cache"
mkdir -p "$TMPDIR"
python3 benchmarks/scripts/summarize_v1.py "$RUN"
if [[ -z "${PLOT_PYTHON:-}" && -x ../MyCppContainer/build/benchmark-plot-venv/bin/python ]]; then
    export PLOT_PYTHON="$PWD/../MyCppContainer/build/benchmark-plot-venv/bin/python"
fi
"${PLOT_PYTHON:-python3}" benchmarks/scripts/plot_v1.py "$RUN"
bash benchmarks/scripts/package_v1.sh "$RUN"
```

原始结果保留在本机 `build/benchmarks/v1/results/20261217T154356_286711Z/`。ZIP 与全量延迟流不纳入 Git。[原始文件校验值](data/raw.sha256) 以解压顶层为基准。历史包为 `build/benchmarks/v1/MyCppAllocator_V1_Benchmark.zip`，SHA-256 为 `3124a814039907735c13723198ebdd17fec41d8081c59be6af5ea8428b352bc7`。新测量有独立编号及哈希。

## 结论与后续研究

本次轨迹中 V1 的热小对象请求耗时较低。稀疏类别、非池化线性查找及 Mixed Churn 尾部体现不同成本。V2 将研究通过分组减少类别数，以降低池元数据和低占用 Chunk 容量浪费。更宽的间隔也可能增加内部碎片，需同时比较映射成本、取整损失和利用率。V3 计划研究页内分配，V4 研究页回收，后续单独规划多线程。
