# MyCppAllocator 性能实验

[English](README.md) · [简体中文](README.zh-CN.md)

各版本使用独立的 CMake 工程，用相同请求轨迹比较分配器策略。阅读版本报告可查看已有结果，按下方命令可采集新数据。

| 单线程研究 | 报告 | 数据 |
| --- | --- | --- |
| SizeClassAllocator V1 · B1–B8 | [English](size_class_allocator/v1/README.md) · [简体中文](size_class_allocator/v1/README.zh-CN.md) | [矩阵](size_class_allocator/v1/data/experiment_matrix.csv) · [数据表](size_class_allocator/v1/data/) |
| V1 vs V2 · B1–B5 | [English](size_class_allocator/v2/README.md) · [简体中文](size_class_allocator/v2/README.zh-CN.md) | [矩阵](size_class_allocator/v2/data/experiment_matrix.csv) · [二次分析](size_class_allocator/v2/scripts/analyze.py) |
| V2 vs V3 · B1–B5 | [English](size_class_allocator/v3/README.md) · [简体中文](size_class_allocator/v3/README.zh-CN.md) | [矩阵](size_class_allocator/v3/data/matrix.csv) · [数据表](size_class_allocator/v3/data/) |
| V3 vs V4 · B1–B4 | [English](size_class_allocator/v4/README.md) · [简体中文](size_class_allocator/v4/README.zh-CN.md) | [矩阵](size_class_allocator/v4/data/matrix.csv) · [数据表](size_class_allocator/v4/data/) |

## 目录

- [common/](common/) 提供轨迹生成、计时和上游统计。
- [size_class_allocator/common/](size_class_allocator/common/) 适配单线程接口。[v1/](size_class_allocator/v1/) 包含八组实验、验证程序及 `variants/` 中的实验对照。[v2/](size_class_allocator/v2/) 独立构建并复用公共循环。[v3/](size_class_allocator/v3/) 比较隔离的 V2/V3 基线及四个实验变体。[v4/](size_class_allocator/v4/) 比较 V3/V4 基线及六个回收策略变体。
- [scripts/](scripts/) 负责 V1 预检、串行测量、分析和打包。每次运行在 `build/benchmarks/v1/results/` 下使用独立 UTC 编号。

### MultiThreadAllocator 后续实验

MTA V0 是每实例一把互斥锁的同步基线。正式性能测量从 MTA V1 开始，届时将用相同工作负载统一比较 V0 和 V1。

```text
benchmarks/multi_thread_allocator/
├── common/
├── v1/    # V0 vs V1
├── v2/    # V1 vs V2
├── v3/    # V1 vs V3，以及 V2 vs V3
└── v4/
```

## 测量与解读

计时前生成请求、槽位索引并准备调用方记录空间。各组对齐请求顺序、原始大小与对齐、存活数量、归还顺序和预热过程。分配循环用 `DoNotOptimize` 保留指针结果，不读写用户载荷。容器实验包含元素写入和容器管理开销。

- V1 每组在一个进程内按注册顺序运行。V2 随机调整用例顺序，每次重复使用独立进程。只统计 `iteration` 行。将 `cpu_time` 和 `real_time` 换算为 ns 后除以 `units` 一次，框架已按迭代次数归一化。逐次按 `1e9 / 每单位 CPU ns` 求吞吐，再取中位数。CV 为样本标准差除以均值。
- `event_wall_ns` 采用内部 `steady_clock` 事件均值，排除准备过程。外层 CPU 和墙钟时间包含驱动程序。单次操作分布由独立程序用预分配缓冲采样，保留时钟开销与异常值。
- 内存单独测量。上游统计包含经过探针申请的页头和块容量，但不含静态对象、未经过探针的动态元数据和驻留页信息。归还上游后 RSS 未必下降。未知量保留为 `N/A`。
- 绑核后，SMT 兄弟线程、频率、负载、ASLR 和进程历史仍可能影响结果。解释小差距前，应在新进程中交替运行顺序复核。

## V4 · 单线程最终版本

V4 运行器从 `v3.0.0` 导出 V3，复制 V4 源码并分别构建 E0/L1/L2/L4/L8/KeepNew 隔离对照。每个正式速度条件使用五个独立进程，延迟、PMU、追踪独立执行。

在记录的 CPU 20 主机从 V4 仓库根运行，依赖见 [V4 报告](size_class_allocator/v4/README.zh-CN.md)。

```bash
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --finish
```

完整记录位于 `build/benchmarks/v4/results/` 及原始 `build/benchmarks/v4/MyCppAllocator_V4_Benchmark.zip`。[校验值](size_class_allocator/v4/data/archive.sha256) · [环境记录](size_class_allocator/v4/data/environment.txt)。报告给出归档复算命令及计时边界。

## V3 · 历史版本

V3 使用线程 CPU 时钟测量速度，使用独立单调时钟采样操作延迟，并单独执行资源追踪及 PMU 统计。每个正式速度用例运行五个独立进程。遍历计时排除构建、首次触碰和析构。运行器从 `v2.0.0` 导出 V2，使用当前签出目录或归档快照的 V3 头文件。

从独立 V3 签出目录执行（或采用原归档的源码快照），确保 CPU 20 可用，依赖详见 [V3 报告](size_class_allocator/v3/README.zh-CN.md)。可通过 `BENCHMARK_DIR` 及 `PLOT_PYTHON` 指定已有 Google Benchmark 和绘图依赖。

```bash
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --finish
```

每次完整实验在 `build/benchmarks/v3/results/` 下使用独立目录。原始归档为 `build/benchmarks/v3/MyCppAllocator_V3_Benchmark.zip`。[归档校验值](size_class_allocator/v3/data/archive.sha256) · [环境](size_class_allocator/v3/data/environment.txt)。报告提供利用已公开数据重绘图表及直接回放归档的命令，无需重复测量矩阵。

## V2 · 历史版本

[V2 运行器](size_class_allocator/v2/scripts/run.py) 从 `v1.0.0` 导出 V1，复制当前工作树中的 V2 头文件和测试，使用相同实验代码分别编译。请在含该标签的 V2 签出目录运行。需要 Linux、GCC/C++20、CMake 3.20+、Ninja、Catch2 3、Google Benchmark 1.9+、Python 3.12+、taskset 和可用 CPU。可通过 `CMAKE_PREFIX_PATH` 指定依赖。perf 提供可选硬件计数。输出保存在 `build/benchmarks/v2/results/` 下。

只复查已公开数据时，用带 NumPy 和 Matplotlib 的 Python 执行第一段命令即可。第二段会重新构建并测量。原始轨迹回放、独立进程复测、汇总及打包见 [V2 复现](size_class_allocator/v2/README.zh-CN.md#复现)。

```bash
mkdir -p build/benchmarks/v2/redraw
export MPLCONFIGDIR="$PWD/build/benchmarks/v2/redraw/mpl"
if [[ -z "${PLOT_PYTHON:-}" && -x ../MyCppContainer/build/benchmark-plot-venv/bin/python ]]; then
    export PLOT_PYTHON="$(realpath -s ../MyCppContainer/build/benchmark-plot-venv/bin/python)"
fi
"${PLOT_PYTHON:-python3}" benchmarks/size_class_allocator/v2/scripts/plot.py build/benchmarks/v2/redraw --published
```

```bash
taskset -pc $$
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 --smoke
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 \
    --repetitions 5 --min-time 0.1 --samples 100000 --perf-passes 16384
```

## V1 · 历史构建与运行

下文直至跨版本比较均使用 V1 接口及 64 类假设。请使用独立的 V1 源码目录。下列命令在仓库根目录导出 V1 文档提交（头文件与测试同 V1 标签）到一个新的空目录，随后在该目录执行 V1 命令。

```bash
mkdir -p build
if [[ -f ../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build/benchmarkConfig.cmake ]]; then
    export CMAKE_PREFIX_PATH="$PWD/../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
fi
V1_DIR="$(mktemp -d "$PWD/build/v1-source.XXXXXX")"
git archive a12bb891cace1aae43704ca19137c033c7fb7d10 | tar -x -C "$V1_DIR"
cd "$V1_DIR"
```

也可从 V1 ZIP 解压后的 `source_snapshot/` 执行。需要 Linux、非 root 用户、Bash、taskset、支持 C++20 的 GCC、CMake 3.20+、Ninja、Catch2 3、Release 版 Google Benchmark 1.9+ CMake 包和 Python 3.10+。可通过 `CMAKE_PREFIX_PATH` 或配置时的 `-Dbenchmark_DIR` 指定已有包。CMake 也会查找 `../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build`。归档不含第三方依赖。

串行执行命令。先检查 `taskset -pc $$`，若 CPU 2 不可用须显式指定允许的核心。每次运行都会重新构建 Release，执行根项目回归，通过 `bin/validate` 检查工作负载、对齐、增长和变体，列出用例并试跑。Smoke 到此结束。Full 继续运行全部组并汇总、绘图、打包。

```bash
mkdir -p build/benchmarks/v1/tmp
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
cmake -S benchmarks -B build/benchmarks/v1 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build/benchmarks/v1 --parallel 2
bash benchmarks/scripts/run_v1.sh --smoke --cpu 2
bash benchmarks/scripts/run_v1.sh --full --cpu 2 --repetitions 5 --min-time 0.1
```

单组也执行预检。加 `--measure-only` 可推迟分析。若某组失败，脚本保留有效数据，继续其他独立组，最终返回非零状态。检查 `manifest.json` 与 `logs/benchmark_run.log`。

```bash
bash benchmarks/scripts/run_v1.sh --group B2 --cpu 2
```

## V1 · 分析与打包

输入运行器打印的**新测量编号**，保留已发布归档原样。统一入口优先使用 `PLOT_PYTHON` 或系统 Python，之后尝试 `../MyCppContainer/build/benchmark-plot-venv/bin/python`。只有绘图需要 NumPy 和 Matplotlib，缺失时仍可生成表格和 ZIP。

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v1/results/$RUN_ID"
bash benchmarks/scripts/finish.sh "$RUN"
```

分步执行时，如有需要，将 `PLOT_PYTHON` 设为已安装这两个库的解释器路径。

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

首个全量包为 `build/benchmarks/v1/MyCppAllocator_V1_Benchmark.zip`，后续包使用独立后缀。对输出路径执行 `unzip -t`，在解压顶层执行 `sha256sum -c SHA256SUMS`。`REPORT.md` 描述本次结果，`source_snapshot/` 中的版本报告记录历史基线。

### 可选复测

使用新完成汇总的全量运行，保持原二进制目录不变。第一个脚本选取 CV 超过 5% 的用例，第二个为 B4 Activate64 的每个变体启动独立进程。两者均保留已有原始复测文件。

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v1/results/$RUN_ID"
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
python3 benchmarks/scripts/recheck_v1.py "$RUN"
bash benchmarks/scripts/recheck_activation.sh "$RUN"
bash benchmarks/scripts/finish.sh "$RUN"
```

### 可选的 Sanitizer 检查

验证程序使用单独目录，正式测量使用 Release。

```bash
mkdir -p build/benchmarks/verification/check
export TMPDIR="$PWD/build/benchmarks/verification"
cmake -S benchmarks -B build/benchmarks/verification -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=g++ -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build build/benchmarks/verification --parallel 2
export ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1
taskset -c 2 build/benchmarks/verification/bin/validate build/benchmarks/verification/check
for app in allocation_bench unpooled_bench growth_bench pool_metadata_bench chunk_policy_bench pmr_container_bench; do
  taskset -c 2 "build/benchmarks/verification/bin/$app" --benchmark_dry_run || break
done
taskset -c 2 build/benchmarks/verification/bin/memory_efficiency > build/benchmarks/verification/check/memory.csv
taskset -c 2 build/benchmarks/verification/bin/latency_bench smoke > build/benchmarks/verification/check/samples.csv
```

## 跨版本比较

V1 使用当前签出的 `include/`。V2 使用隔离快照并导出 `raw/request_traces.csv.gz`。每个版本使用独立签出和构建目录，保留提交、工作区状态、源码哈希、编译选项、环境和归档校验值。即使固定种子，标准库分布和洗牌实现也可能改变，因此应比对 `raw/requests.csv` 及槽位顺序。优先与上一版对照相同用例、单位和计时边界。
