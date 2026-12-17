# V1 实验方法

## 复现和口径

单线程。taskset 绑定 manifest 中的逻辑 CPU。每组独立进程，同一进程内按注册顺序运行，非并发。Google Benchmark Release 采用 --benchmark_min_time=0.1s 和 5 次重复（精确参数见 manifest）。最短时间是框架的自动迭代校准目标，单条重复及内部事件不保证恰好 100 ms。首次执行包含校准。没有通过强制改频、清缓存或刷新 malloc 改变机器。日志记录各组启动时负载。三种验证分别覆盖工程回归、独立 validate、完整一轮 dry run。正式程序不链接 Sanitizer。

B1–B6 JSON 中仅 run_type=iteration 参与统计，aggregate 原样保留。乘原始 time_unit 对应因子得到 ns，除以每轮 units 得每单位 CPU 和 wall 时间。units 已是每个 Google Benchmark 迭代的工作量，不再次除 iterations。每条记录使用 SetItemsProcessed(iterations × units)。吞吐用 1e9 / CPU ns，按重复独立换算再取中位数。主指标 ns_* 在 metric=cpu_ns 时是归一化 CPU 时间。样本标准差分母 n−1，CV 是标准差/均值。comparison_summary 为匹配 mode、workload、N、计时边界后的基线中位数/候选中位数，>1 说明候选耗时较小。B1–B3 基线 Direct，B4 Array，B5 Hybrid，B6 PMR。retest 筛选主指标 CV 超过 5% 的行，不排除任何测量。

B2 单项、查找、B3 和 B4 分离事件使用稳态时钟嵌套计时。event_ns 是一条重复内每次独立计时的均值，summary 的 metric=event_wall_ns 用此列。原始 JSON cpu_time、real_time 以及 CSV cpu_*、real_* 对这些行覆盖整个外层驱动，包括状态重建，不能充当事件延迟。B8 的空时钟用于说明分辨率，任何数据均未扣减时钟开销。B4 Activate 结果是激活前 N 个类的整批总时间。B6 是完整工作负载 CPU 时间。N 在 B3 是分配序号，0 表示预置 Free List，在 B8 是样本数。

## 请求和路径

公共 mt19937 种子 42。请求/位置序列长 4096，在计时前生成。raw/requests.csv 记录 11 条轨迹及 256/4096 槽位，workload_histograms 的 0 桶表示非池化。Uniform 顺序为 8/8、16/16、24/8、32/32、64/64、96/32、256/16、512/64。ShuffledUniform 仅洗牌。Random 取 1–512 均匀字节和 1–64 七种二次幂对齐。Mixed 以 1/10 概率均匀取 513/8、4096/16、32/128。相同分布不意味着相同类别频率。具体比例见 processed/request_counts.csv。固定及混合请求均使用原始大小与对齐归还。计时不触碰用户载荷，B6 的实际容器写入除外。指针经 DoNotOptimize 逃逸。

- B1 即取即还和 Churn 每迭代 4096 对，Batch 每迭代 N 对。Warm 先空跑相同轨迹。Batch 取前 N 个，先连续申请再 FIFO 归还。Cold 用 PauseTiming 排除新建、析构分配器和调用方数组初始化，包含申请及逐个归还。池在析构时归还 Chunk 的成本被排除。Churn 先建立 N 个存活对象并预跑一次替换轨迹，每一步选槽、释放旧记录并放入新请求，最后清理在计时外。固定池使用真正物理对齐及相同容量公式。PMR、StdPool、NewDelete 通过 memory_resource 接口，Direct 直接调用。
- B2 基础单项在配对路径上拆出一次申请或一次释放，Pair 使用完整循环。查找固定 4096/16，按当前位置选首、N/2、末或种子 42 随机索引。计时后外部数组同步执行覆盖空位、补充末尾，N 保持不变。probes 为理论检查次数的平均值（下标加一），非硬件测量。Slots 在独立的对齐缓冲中复用刚归还的固定槽，只有一个待复用空位。清理时缓冲一次性析构。该路径仅解释机制。
- B3 每次创建新分配器并在计时外建立状态。64/8 物理类别 64/64，每 64 个 Block 一个 Chunk。第 1 次首次请求，第 2 次 Bump，第 65/129/193 次普通增长。FixedBlockPool::append_chunk 向 SmallVector<PoolChunk,4> 追加，grow 翻倍，故第 257、513 次同时跨越 4、8 个描述符。validate 独立验证对应上游次数。事件后由析构统一回收。
- B4 Array 使用生产类。UniquePtrLazy 和 OptionalLazy 只接收合法池化请求。构造、析构分别计时，Lifecycle 覆盖整个空对象生命周期。Activate 依次申请前 N 个类别首块，含首次 Chunk 成本。热路径同 B1。metadata.csv 的 active 为使用类别，constructed 为已构造 Pool 数量；dynamic_pool_bytes 仅包含独立分配的 Pool 对象有效负载，不含任何分配器隐藏开销。Optional 仍内嵌存储。
- B5 Hybrid 使用生产实现，FixedCount=64，FixedBytes=floor(4096/size)，变体保留 array、借用指针、空非池化 vector 的布局和相同的池化路径。比较四种代表类别的冷启动规模及选定的热批量和 Churn。空间另测。time_space.csv 按策略、工作负载、规模、模式匹配。Cold 和 Batch 的空间数据从空分配器建立一次同规模容量，未累计热循环调用次数。
- B6 相同容器类型与种子 42 的相同整数顺序。每个 CPU 工作负载执行一次构造、填充及析构，包含所需的申请、释放、元素构造与搬迁。Vector Push 无 reserve，Reserve 包括 reserve，Sized 用 assign(n,42)，Reuse 预留一次后反复 clear 和填充。List Clear 复用空列表，Build 重建，Churn 占有 N 个节点后循环 N 次 pop_front/push_back。Map Build/Reserve 构造及插入 N 个键值，Churn 预填后按相同顺序做 N 次 erase/emplace。rehash 表示桶数相对操作前变化，包含 reserve，不统计变化次数。String Assign 和 Append 分别为一次赋值和逐字符增长。alloc_calls 等计数取自计时外独立的前端探针，统计容器发出的请求。Reuse/Churn 排除最初建立状态及最终销毁。配置见 logs/validation.log。
- B7 以独立 Tracker 包裹底层 new_delete_resource。Batch 记录 empty/full/half/retained/released，Churn 额外每 256 次替换采样，8192 次后执行相同清理。summary 的 Churn 行使用末次替换后的存活状态，peak_total 为整个轨迹峰值。NewDelete 的 release 仅为清空后的观察；StdPool 用其 release。requested 为原始字节，live_block 为生产类/变体的映射后大小之和，非池化取 max(1,bytes)。内部碎片 = live_block − requested，率 = 碎片/live_block，利用率 = requested/outstanding。分母为零或底层布局未知用 N/A。active_classes 是已触及类别数。chunks 与 chunk_bytes 是扣除 V1 非池化后的累计值。total_bytes 是累计申请，outstanding 是当前值，peak 是运行至该点的最大值。
- B8 逐次记录 steady_clock 墙钟 ns。先分配样本缓冲，所有输出在各路径测量后。固定、洗牌和随机为一对申请归还；Mixed 为 N=4096 的一次替换；Unpooled 为独立的申请或释放。Growth 是只计一次申请的全新状态。输出顺序即采样顺序，分位数用 nearest rank（排序后第 ceil(pN) 项，从 1 开始）。保留全部异常值，timer_overhead.csv 直接来自 Empty 分布。
