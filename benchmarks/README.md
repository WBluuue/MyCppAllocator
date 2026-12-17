# MyCppAllocator · V1 单线程基线

压缩包中先读 REPORT.md、methodology.md、limitations.md 和 experiment_matrix.csv。工作目录为仓库根目录。若从 ZIP 复现，请先进入 source_snapshot/。快照含根项目、测试和独立 benchmarks 工程，不依赖 Git 历史。environment/source.sha256 标记正式测量启动时已有的源码，SHA256SUMS 覆盖归档文件。打包脚本会补入后续完成的处理工具和说明。

## 环境

Linux 非 root 用户，taskset，Bash，GCC/C++20，CMake 3.20+，Ninja，Catch2 3，Google Benchmark 1.9+ Release CMake 包，Python 3.10+。NumPy 和 Matplotlib 只用于作图。系统找不到时可通过 CMAKE_PREFIX_PATH 或 -Dbenchmark_DIR 指定已有构建。当前机器还会查找同级 MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build 中的 Release 配置，只读复用 Google Benchmark。归档不含第三方库。PLOT_PYTHON 可以指定已有绘图解释器，默认查找系统和同级项目既有的 benchmark-plot-venv。不会联网、安装软件或更改系统开关。

## 独立编译

```bash
mkdir -p build/benchmarks/v1/tmp
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
cmake -S benchmarks -B build/benchmarks/v1 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build/benchmarks/v1 --parallel 2
```

可执行文件在 build/benchmarks/v1/bin，包含 validate 和实验矩阵列出的 8 个程序。正式运行入口自动完成 Release 构建、根工程回归、验证、矩阵生成、Smoke、串行正式测量、汇总、绘图和打包。每次生成独立 UTC Run ID。不要同时启动两个入口。

```bash
bash benchmarks/scripts/run_v1.sh --smoke --cpu 2
bash benchmarks/scripts/run_v1.sh --full --cpu 2 --repetitions 5 --min-time 0.1
bash benchmarks/scripts/run_v1.sh --group B2 --cpu 2
```

单组运行仍会执行通用预检。正式测量单组失败会保留有效结果并继续，最后返回非零状态。查看运行目录 manifest.json、logs/benchmark_run.log 与分组日志。若只需采集，增加 --measure-only。查看结果路径后，在仓库根目录复制以下命令，交互输入已有的 Run ID。

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v1/results/$RUN_ID"
bash benchmarks/scripts/finish.sh "$RUN"
```

finish.sh 包含以下可分步执行的操作。若系统 Python 无绘图库，可使用已存在的虚拟环境并指定 Python 路径。

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v1/results/$RUN_ID"
export MPLCONFIGDIR="$PWD/build/benchmarks/v1/tmp/mpl"
export XDG_CACHE_HOME="$PWD/build/benchmarks/v1/tmp/cache"
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
python3 benchmarks/scripts/summarize_v1.py "$RUN"
python3 benchmarks/scripts/plot_v1.py "$RUN"
bash benchmarks/scripts/package_v1.sh "$RUN"
```

首次全量包使用 build/benchmarks/v1/MyCppAllocator_V1_Benchmark.zip。已有同名文件时会保留并生成独立后缀。用 unzip -t 检查，再解压并在顶层目录运行 sha256sum -c SHA256SUMS。仅有图表依赖缺失时仍可生成统计表和 ZIP。

## 版本

common/ 管理请求、计时和统计，size_class_allocator/common/ 连接当前单线程 API，size_class_allocator/v1/ 组织 B1–B8 以及 variants/。未来并发实验另建 concurrent_allocator/。目录名并不固定生产源码。后续版本请使用独立签出、独立构建目录和环境记录，保存各自的请求 CSV 与归档校验值。先核对请求顺序、原始对齐和计时范围，再进行相同场景比较。

## 可选的独立复测

进入原始工作区并确保 build/benchmarks/v1/bin 仍对应本次构建。全量运行并汇总后，下面的操作会为新一轮运行选择 CV 超过 5% 的速度用例，随后分别在三个进程中测量 B4 的 64 类激活。复测脚本拒绝覆盖已存在的原始复测记录。单组报告无需执行此步骤。

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v1/results/$RUN_ID"
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
python3 benchmarks/scripts/recheck_v1.py "$RUN"
bash benchmarks/scripts/recheck_activation.sh "$RUN"
bash benchmarks/scripts/finish.sh "$RUN"
```

单独检查实验程序内存安全（与正式构建隔离）：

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
